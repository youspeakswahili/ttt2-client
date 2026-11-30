// TTT2 Client - builds the game on the player's own PC (see gamebuild.h).
#include "gamebuild.h"
#include "ini.h"
#include "platform.h"
#include "miniz.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

namespace gamebuild {
namespace {

std::string Slash(std::string p) { std::replace(p.begin(), p.end(), '\\', '/'); return p; }
std::string Quote(const std::string& a) { return "\"" + Slash(a) + "\""; }
bool EndsWith(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }
std::string Base(const std::string& p) { const size_t k = p.find_last_of("\\/"); return k == std::string::npos ? p : p.substr(k + 1); }
std::string Tail(const std::string& out, size_t lines)   // the last lines of a program's output, for the log
{
    size_t at = out.size(), n = 0;
    while (at > 0 && n < lines) { at = out.rfind('\n', at - 1); if (at == std::string::npos) { at = 0; break; } ++n; }
    return out.substr(at);
}

// A response file: one quoted argument a line (forward slashes: no backslash escapes to worry about)
bool WriteRsp(const std::string& path, const std::vector<std::string>& args)
{
    std::string t;
    for (const auto& a : args) t += Quote(a) + "\n";
    return plat::WriteText(path, t);
}

bool Unzip(const std::string& zip, const std::string& to, const std::function<void(float)>& progress, std::string& error)
{
    mz_zip_archive za{};
    if (!mz_zip_reader_init_file(&za, zip.c_str(), 0)) { error = "the compiler download is not a valid zip"; return false; }
    const mz_uint n = mz_zip_reader_get_num_files(&za);
    for (mz_uint i = 0; i < n; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&za, i, &st)) continue;
        std::string name = st.m_filename;
        if (name.find("..") != std::string::npos) continue;
        const std::string out = plat::JoinPath(to, name);
        if (mz_zip_reader_is_file_a_directory(&za, i)) { plat::MakeDir(out); continue; }
        const size_t slash = out.find_last_of("\\/");
        if (slash != std::string::npos) plat::MakeDir(out.substr(0, slash));
        if (!mz_zip_reader_extract_to_file(&za, i, out.c_str(), 0)) {
            error = "could not unpack " + name;
            mz_zip_reader_end(&za);
            return false;
        }
        if (i % 200 == 0) progress(float(i) / float(n));
    }
    mz_zip_reader_end(&za);
    return true;
}

} // namespace

std::string KitDir()
{
    const std::string beside = plat::JoinPath(plat::ExeDir(), "game kit");
    return plat::DirExists(beside) ? beside : plat::ExeDir();
}

std::string InstalledStamp(const std::string& dest)
{
    std::string t;
    plat::ReadText(plat::JoinPath(plat::JoinPath(dest, "build"), "own.stamp"), t);
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    return t;
}
std::string KitStamp()
{
    // read each time (a ~2 MB file, checked only now and then): a kit updated while the client is open is seen
    return plat::Sha256File(plat::JoinPath(plat::JoinPath(KitDir(), "lib"), "libttt2own.a"));
}

bool Build(const std::string& dest, const std::string& rexglue, const std::string& logFile, float p0, float p1, const Steps& s,
           std::string& error)
{
    auto at = [&](float f) { return p0 + (p1 - p0) * f; };
    const std::string kit = KitDir();
    IniFile k;
    std::string kt;
    if (plat::ReadText(plat::JoinPath(kit, "kit.ini"), kt)) k.Parse(kt);
    if (kt.empty()) { error = "the \"game kit\" folder is missing next to the client. Extract the whole client zip"; return false; }
    const std::string tcName = k.Get("toolchain", "folder", ""), tcUrl = k.Get("toolchain", "url", ""), tcSha = k.Get("toolchain", "sha256", "");

    // 1. the compiler: downloaded once (about 190 MB), checked against its known SHA-256, unpacked into the client's data
    const std::string tcRoot = plat::JoinPath(plat::ClientDataDir(), "toolchain");
    const std::string tcDir = plat::JoinPath(tcRoot, tcName);
    const std::string cxx = plat::JoinPath(plat::JoinPath(tcDir, "bin"), "x86_64-w64-mingw32-clang++.exe");
    if (!plat::FileExists(cxx)) {
        plat::MakeDir(tcRoot);
        const std::string zip = plat::JoinPath(tcRoot, tcName + ".zip");
        if (plat::Sha256File(zip) != tcSha) {
            s.say("Downloading the compiler (about 190 MB, once)", at(0.0f));
            s.line("Compiler: " + tcUrl);
            std::string err;
            if (!plat::HttpDownload(tcUrl, zip, err, [&](uint64_t done, uint64_t total) {
                    if (total) s.say("Downloading the compiler: " + std::to_string(done >> 20) + " of " + std::to_string(total >> 20) + " MB",
                                     at(0.15f * float(double(done) / double(total))));
                })) {
                error = "the compiler download failed (" + err + ")";
                return false;
            }
            if (plat::Sha256File(zip) != tcSha) { plat::DeleteFileAt(zip); error = "the compiler download came out different from the expected file; try again"; return false; }
        }
        s.say("Unpacking the compiler", at(0.15f));
        std::string err;
        if (!Unzip(zip, tcRoot, [&](float f) { s.say("Unpacking the compiler", at(0.15f + 0.05f * f)); }, err)) { error = err; return false; }
        if (!plat::FileExists(cxx)) { error = "the compiler is not where it should be after unpacking"; return false; }
        plat::DeleteFileAt(zip);
    }

    // 2. codegen: the game on this disc, as C++ (in dest\build\generated)
    const std::string work = plat::JoinPath(dest, "build");
    const std::string gen = plat::JoinPath(work, "generated");
    const std::string obj = plat::JoinPath(work, "obj");
    plat::MakeDir(work);
    plat::MakeDir(obj);
    std::string manifest;
    if (!plat::ReadText(plat::JoinPath(kit, "ttt2_manifest.toml"), manifest)) { error = "the game kit has no ttt2_manifest.toml"; return false; }
    if (!plat::WriteText(plat::JoinPath(work, "ttt2_manifest.toml"), manifest)) { error = "could not write in " + work; return false; }
    auto fingerprint = [&]() {
        std::vector<std::string> heads;
        for (const auto& f : plat::ListFilesRecursive(gen))
            if (Base(f).rfind("ttt2_funcs", 0) == 0 && EndsWith(f, ".h")) heads.push_back(f);
        std::sort(heads.begin(), heads.end(), [](const std::string& x, const std::string& y) { return Base(x) < Base(y); });
        std::string all;
        for (const auto& h : heads) {
            std::string t;
            plat::ReadText(h, t);
            t.erase(std::remove(t.begin(), t.end(), '\r'), t.end());
            all += Base(h) + "\n" + t;
        }
        const std::string tmp = plat::JoinPath(work, "funcs.fingerprint");
        plat::WriteBinary(tmp, all);
        const std::string fp = plat::Sha256File(tmp);
        plat::DeleteFileAt(tmp);
        return fp;
    };
    const std::string want = k.Get("game", "funcs_sha256", "");
    for (int attempt = 0;; ++attempt) {
        const bool cached = plat::FileExists(plat::JoinPath(gen, "ttt2_init.cpp"));
        if (!cached) {
            s.say("Turning the game into code (a minute or two)", at(0.2f));
            std::string err;
            const int rc = plat::RunHiddenAndWait(rexglue, "--log-file " + Quote(logFile) + " codegen " + Quote(plat::JoinPath(work, "ttt2_manifest.toml")), work, err, {});
            // judged by what it wrote: rexglue can crash while shutting down after a finished run (MEASURED 2026-11-28:
            // "Codegen summary: 424 written", then 0xC0000374 on exit) - the fingerprint below checks the code itself
            const bool wrote = plat::FileExists(plat::JoinPath(gen, "codegen.build.stamp")) && plat::FileExists(plat::JoinPath(gen, "ttt2_init.cpp"));
            if (rc != 0 && wrote) s.line("rexglue stopped with code " + std::to_string(rc) + " after writing the code; carrying on.");
            if (!wrote) {
                error = "turning the game into code failed (code " + std::to_string(rc) + (err.empty() ? "" : ", " + err) + "; see \"setup log.txt\")";
                return false;
            }
        }
        // the code must declare the game's functions exactly as our own code was built against
        const std::string fp = fingerprint();
        if (fp == want) break;
        if (cached && attempt == 0) {   // made by an older client: made again
            s.line("The code from an earlier build is out of date; making it again.");
            for (const auto& f : plat::ListFilesRecursive(gen)) plat::DeleteFileAt(f);
            for (const auto& f : plat::ListFilesRecursive(obj)) plat::DeleteFileAt(f);
            continue;
        }
        s.line("The code's fingerprint: " + fp);
        error = "the code made from this disc does not match this client's own code. Is it Tekken Tag Tournament 2 with Title Update 3?";
        return false;
    }

    // 3. compile: every generated file on all but one of the PC's cores
    const std::string inc = plat::JoinPath(kit, "include");
    std::vector<std::string> common = { "-DIMGUI_USER_CONFIG=\\\"rex/ui/imgui_config.h\\\"", "-DNOMINMAX", "-DREX_PHYSICAL_OFFSET_IN_CODE=0",
                                        "-DWIN32_LEAN_AND_MEAN", "-I" + Slash(gen), "-I" + Slash(plat::JoinPath(inc, "sdk")),
                                        "-I" + Slash(plat::JoinPath(inc, "rexsdk")), "-I" + Slash(plat::JoinPath(inc, "imgui")),
                                        "-I" + Slash(plat::JoinPath(inc, "simde")), "-I" + Slash(plat::JoinPath(inc, "simde/simde")),
                                        "-isystem", plat::JoinPath(inc, "compat"), "-w", "-O3", "-DNDEBUG", "-std=gnu++23", "-msse4.1", "-g0" };
    const std::string pchH = plat::JoinPath(obj, "pch.hxx"), pch = plat::JoinPath(obj, "pch.pch");
    // the parts already compiled are kept only while the headers and flags they were compiled with are the same: a
    // client whose kit's headers changed (the SDK's layouts) recompiles them all - a part built against other headers
    // links fine and then breaks at run time
    {
        std::vector<std::string> hs = plat::ListFilesRecursive(inc);
        std::sort(hs.begin(), hs.end());
        std::string all;
        for (const auto& a : common) all += a + "\n";
        for (const auto& h : hs) {
            std::string t;
            plat::ReadText(h, t);
            all += h.substr(inc.size()) + "\n" + std::to_string(t.size()) + "\n" + t;
        }
        const std::string tmp = plat::JoinPath(work, "headers.fingerprint");
        plat::WriteBinary(tmp, all);
        const std::string hfp = plat::Sha256File(tmp);
        plat::DeleteFileAt(tmp);
        const std::string stampFile = plat::JoinPath(obj, "headers.stamp");
        std::string was;
        plat::ReadText(stampFile, was);
        while (!was.empty() && (was.back() == '\n' || was.back() == '\r')) was.pop_back();
        // (no stamp yet: parts an earlier client compiled, before stamps were kept - kept, as that client did)
        if (!was.empty() && was != hfp) {
            s.line("This client's headers differ from the last build's: every part is compiled again.");
            for (const auto& f : plat::ListFilesRecursive(obj))
                if (EndsWith(f, ".o") || EndsWith(f, ".part")) plat::DeleteFileAt(f);
        }
        if (was != hfp) plat::WriteText(stampFile, hfp + "\n");
    }
    std::vector<std::string> sources;
    for (const auto& f : plat::ListFilesRecursive(gen))
        if (Base(f).rfind("ttt2_", 0) == 0 && EndsWith(f, ".cpp")) sources.push_back(f);
    if (sources.empty()) { error = "there is no generated code to compile"; return false; }
    {
        plat::WriteText(pchH, "#include \"ttt2_pch.h\"\n");
        auto a = common;
        a.insert(a.end(), { "-fpch-instantiate-templates", "-Xclang", "-emit-pch", "-x", "c++-header", "-o", pch, "-c", pchH });
        const std::string rsp = plat::JoinPath(obj, "pch.rsp");
        WriteRsp(rsp, a);
        std::string out, err;
        s.say("Compiling the game: getting ready", at(0.3f));
        if (plat::RunCapture(cxx, "@" + Quote(rsp), work, out, err) != 0) {
            s.line(Tail(out, 20));
            error = "compiling failed at the start (" + (err.empty() ? std::string("see the log") : err) + ")";
            return false;
        }
    }
    std::atomic<size_t> next{ 0 }, done{ 0 };
    std::atomic<bool> failed{ false };
    std::mutex fm;
    std::string firstFail;
    const int threads = std::max(1, plat::CpuCount() - 1);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (size_t i; !failed && (i = next++) < sources.size();) {
                const std::string o = plat::JoinPath(obj, Base(sources[i]) + ".o");
                if (!plat::FileExists(o)) {   // (a build that stopped halfway carries on where it was)
                    auto a = common;
                    a.insert(a.end(), { "-Xclang", "-include-pch", "-Xclang", pch, "-o", o + ".part", "-c", sources[i] });
                    const std::string rsp = o + ".rsp";
                    WriteRsp(rsp, a);
                    std::string out, err;
                    if (plat::RunCapture(cxx, "@" + Quote(rsp), work, out, err) != 0) {
                        std::lock_guard l(fm);
                        if (!failed.exchange(true)) firstFail = Base(sources[i]) + ":\n" + Tail(out, 20) + err;
                        return;
                    }
                    plat::MoveFileReplace(o + ".part", o);
                    plat::DeleteFileAt(rsp);
                }
                ++done;
            }
        });
    while (done < sources.size() && !failed) {
        s.say("Compiling the game: " + std::to_string(done.load()) + " of " + std::to_string(sources.size()) + " parts",
              at(0.32f + 0.6f * float(done.load()) / float(sources.size())));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    for (auto& th : pool) th.join();
    if (!failed) s.say("Compiling the game: " + std::to_string(sources.size()) + " of " + std::to_string(sources.size()) + " parts", at(0.92f));
    if (failed) { s.line(firstFail); error = "compiling the game failed (see the log)"; return false; }

    // 4. link: the game's code with our own (lib\libttt2own.a) and the SDK's libraries
    s.say("Linking the game", at(0.93f));
    const std::string lib = plat::JoinPath(kit, "lib");
    std::vector<std::string> a = { "-O3", "-static", "-mwindows" };
    for (const auto& src : sources) a.push_back(plat::JoinPath(obj, Base(src) + ".o"));
    a.push_back("-Wl,--whole-archive");
    a.push_back(plat::JoinPath(lib, "libttt2own.a"));
    a.push_back("-Wl,--no-whole-archive");
    for (const char* l : { "-lws2_32", "@libopus.a", "-lwinmm", "@librexxenos.a", "@libxxhash.a", "@librexxam.dll.a", "@librexxbdm.dll.a",
                           "@librexapp.dll.a", "@librexkernel.dll.a", "@librexppc.dll.a", "@librexbase.dll.a", "-lkernel32", "-luser32",
                           "-lgdi32", "-lwinspool", "-lshell32", "-lole32", "-loleaut32", "-luuid", "-lcomdlg32", "-ladvapi32" })
        a.push_back(l[0] == '@' ? plat::JoinPath(lib, l + 1) : std::string(l));
    const std::string exe = plat::JoinPath(dest, std::string(plat::kGameExe) + ".new");
    a.push_back("-o");
    a.push_back(exe);
    const std::string rsp = plat::JoinPath(obj, "link.rsp");
    WriteRsp(rsp, a);
    std::string out, err;
    if (plat::RunCapture(cxx, "@" + Quote(rsp), work, out, err) != 0 || !plat::FileExists(exe)) {
        s.line(Tail(out, 30));
        error = "linking the game failed (see the log)";
        return false;
    }
    if (!plat::MoveFileReplace(exe, plat::JoinPath(dest, plat::kGameExe))) { error = "could not put ttt2.exe in place. Is the game still running?"; return false; }
    plat::WriteText(plat::JoinPath(work, "own.stamp"), KitStamp() + "\n");
    s.line("The game was built on this PC from your disc: " + std::to_string(sources.size()) + " parts.");
    return true;
}

} // namespace gamebuild
