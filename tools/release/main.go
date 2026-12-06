// release: signs and zips a client release.
//
//	release -genkey -key release-signing.key     makes a key pair; prints the public key for client/update_key.h
//	release -key release-signing.key -dir "pkg/TTT2 Client" -version 0.1.7 -out TTT2-Client-0.1.7.zip
//	release -verify TTT2-Client-0.1.7.zip -pubfile client/update_key.h   checks a signed zip as the client would
//
// With -pubfile, signing refuses a key whose public half is not the one built into the client (an update signed with
// it would be refused by every player's client).
//
// The zip holds the folder "TTT2 Client/" with every file, plus manifest.txt (version and the SHA-512 of each file)
// and manifest.sig (the Ed25519 signature of manifest.txt, hex). The client installs an update only when the
// signature checks out against the public key built into it and every file matches its hash.
package main

import (
	"archive/zip"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha512"
	"encoding/hex"
	"flag"
	"fmt"
	"io"
	"io/fs"
	"log"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

func main() {
	genkey := flag.Bool("genkey", false, "make a new signing key")
	keyPath := flag.String("key", "release-signing.key", "the private signing key (keep it secret)")
	dir := flag.String("dir", "", "folder to release (becomes \"TTT2 Client/\" in the zip)")
	version := flag.String("version", "", "version, e.g. 0.1.7")
	out := flag.String("out", "", "zip to write")
	verify := flag.String("verify", "", "a signed zip to check against -pubfile")
	pubFile := flag.String("pubfile", "", "client/update_key.h: the public key the client checks updates with")
	flag.Parse()

	var pub ed25519.PublicKey
	if *pubFile != "" {
		pub = readPub(*pubFile)
	}
	if *verify != "" {
		if pub == nil {
			log.Fatal("-verify needs -pubfile")
		}
		verifyZip(*verify, pub)
		return
	}

	if *genkey {
		if _, err := os.Stat(*keyPath); err == nil {
			log.Fatalf("%s already exists; not overwriting a signing key", *keyPath)
		}
		pub, priv, err := ed25519.GenerateKey(rand.Reader)
		if err != nil {
			log.Fatal(err)
		}
		if err := os.WriteFile(*keyPath, []byte(hex.EncodeToString(priv.Seed())+"\n"), 0o600); err != nil {
			log.Fatal(err)
		}
		fmt.Println(cArray(pub))
		return
	}
	if *dir == "" || *version == "" || *out == "" {
		log.Fatal("need -dir, -version and -out")
	}
	seedHex, err := os.ReadFile(*keyPath)
	if err != nil {
		log.Fatal(err)
	}
	seed, err := hex.DecodeString(strings.TrimSpace(string(seedHex)))
	if err != nil || len(seed) != ed25519.SeedSize {
		log.Fatal("the key file is not a signing key")
	}
	priv := ed25519.NewKeyFromSeed(seed)
	if pub != nil && !pub.Equal(priv.Public()) {
		log.Fatal("this signing key is not the one the client checks updates with (-pubfile): not signed")
	}

	var files []string
	err = filepath.WalkDir(*dir, func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		rel, _ := filepath.Rel(*dir, p)
		rel = filepath.ToSlash(rel)
		if rel == "manifest.txt" || rel == "manifest.sig" {
			return nil
		}
		files = append(files, rel)
		return nil
	})
	if err != nil {
		log.Fatal(err)
	}
	sort.Strings(files)

	var manifest strings.Builder
	fmt.Fprintf(&manifest, "ttt2-client %s\n", *version)
	for _, f := range files {
		data, err := os.ReadFile(filepath.Join(*dir, f))
		if err != nil {
			log.Fatal(err)
		}
		sum := sha512.Sum512(data)
		fmt.Fprintf(&manifest, "%s %d %s\n", hex.EncodeToString(sum[:]), len(data), f)
	}
	sig := ed25519.Sign(priv, []byte(manifest.String()))

	zf, err := os.Create(*out)
	if err != nil {
		log.Fatal(err)
	}
	zw := zip.NewWriter(zf)
	add := func(name string, r io.Reader) {
		w, err := zw.CreateHeader(&zip.FileHeader{Name: "TTT2 Client/" + name, Method: zip.Deflate})
		if err != nil {
			log.Fatal(err)
		}
		if _, err := io.Copy(w, r); err != nil {
			log.Fatal(err)
		}
	}
	for _, f := range files {
		fh, err := os.Open(filepath.Join(*dir, f))
		if err != nil {
			log.Fatal(err)
		}
		add(f, fh)
		fh.Close()
	}
	add("manifest.txt", strings.NewReader(manifest.String()))
	add("manifest.sig", strings.NewReader(hex.EncodeToString(sig)+"\n"))
	if err := zw.Close(); err != nil {
		log.Fatal(err)
	}
	zf.Close()
	fmt.Printf("%s: %d files, signed\n", *out, len(files))
}

func cArray(b []byte) string {
	parts := make([]string, len(b))
	for i, x := range b {
		parts[i] = fmt.Sprintf("0x%02x", x)
	}
	return "{ " + strings.Join(parts, ", ") + " }"
}

// readPub: the 32 bytes of kReleasePublicKey from client/update_key.h
func readPub(path string) ed25519.PublicKey {
	text, err := os.ReadFile(path)
	if err != nil {
		log.Fatal(err)
	}
	s := string(text)
	at := strings.Index(s, "kReleasePublicKey")
	if at < 0 {
		log.Fatal("no kReleasePublicKey in ", path)
	}
	s = s[at:]
	open, end := strings.Index(s, "{"), strings.Index(s, "}")
	if open < 0 || end < open {
		log.Fatal("kReleasePublicKey unreadable in ", path)
	}
	var key []byte
	for _, part := range strings.Split(s[open+1:end], ",") {
		part = strings.TrimSpace(part)
		if part == "" {
			continue
		}
		var b byte
		if _, err := fmt.Sscanf(part, "0x%02x", &b); err != nil {
			log.Fatal("kReleasePublicKey unreadable in ", path, ": ", part)
		}
		key = append(key, b)
	}
	if len(key) != ed25519.PublicKeySize {
		log.Fatal("kReleasePublicKey is not 32 bytes in ", path)
	}
	return ed25519.PublicKey(key)
}

// verifyZip: the manifest's signature, then every file against its hash and size, and nothing in the zip unlisted
func verifyZip(path string, pub ed25519.PublicKey) {
	zr, err := zip.OpenReader(path)
	if err != nil {
		log.Fatal(err)
	}
	defer zr.Close()
	files := map[string]*zip.File{}
	for _, f := range zr.File {
		if !f.FileInfo().IsDir() {
			files[strings.TrimPrefix(f.Name, "TTT2 Client/")] = f
		}
	}
	read := func(name string) []byte {
		f, ok := files[name]
		if !ok {
			log.Fatal(path, ": no ", name)
		}
		r, err := f.Open()
		if err != nil {
			log.Fatal(err)
		}
		defer r.Close()
		b, err := io.ReadAll(r)
		if err != nil {
			log.Fatal(err)
		}
		return b
	}
	manifest := read("manifest.txt")
	sig, err := hex.DecodeString(strings.TrimSpace(string(read("manifest.sig"))))
	if err != nil || !ed25519.Verify(pub, manifest, sig) {
		log.Fatal(path, ": the signature does not check out")
	}
	lines := strings.Split(strings.TrimRight(string(manifest), "\n"), "\n")
	listed := map[string]bool{"manifest.txt": true, "manifest.sig": true}
	for _, l := range lines[1:] {
		var sum string
		var size int
		parts := strings.SplitN(l, " ", 3)
		if len(parts) != 3 {
			log.Fatal(path, ": a bad manifest line: ", l)
		}
		sum = parts[0]
		if _, err := fmt.Sscanf(parts[1], "%d", &size); err != nil {
			log.Fatal(path, ": a bad manifest line: ", l)
		}
		data := read(parts[2])
		got := sha512.Sum512(data)
		if hex.EncodeToString(got[:]) != sum || len(data) != size {
			log.Fatal(path, ": ", parts[2], " does not match the manifest")
		}
		listed[parts[2]] = true
	}
	for name := range files {
		if !listed[name] {
			log.Fatal(path, ": ", name, " is in the zip but not in the manifest")
		}
	}
	fmt.Printf("%s: %s, %d files, the signature and every file check out\n", path, lines[0], len(lines)-1)
}
