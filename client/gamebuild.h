// TTT2 Client - builds the game on the player's own PC: rexglue turns the game on their disc into C++ (codegen), a
// compiler (llvm-mingw, downloaded once from its own GitHub release) compiles it, and it is linked with our own code
// (ready-built, in the client's "game kit"). Nothing of the game ships with the client.
#pragma once
#include <functional>
#include <string>

namespace gamebuild {

struct Steps {
    std::function<void(const std::string&, float)> say;   // a step's text and overall progress (0..1)
    std::function<void(const std::string&)> line;          // a line for the log
};

// The "game kit" folder next to the client (or its own folder)
std::string KitDir();
// Which of our own code the game in dest was built with, and which this client has (SHA-256 of lib\libttt2own.a):
// different = the game is linked again (BringBuild / UpdateBuild)
std::string InstalledStamp(const std::string& dest);
std::string KitStamp();
// Builds ttt2.exe in dest (dest\game holds the disc's files and default.xexp). work: dest\build. Progress runs from
// p0 to p1. False with error set when a step fails.
bool Build(const std::string& dest, const std::string& rexglue, const std::string& logFile, float p0, float p1, const Steps& s,
           std::string& error);

} // namespace gamebuild
