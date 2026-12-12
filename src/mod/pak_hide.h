#pragma once
// Research: makes costume folders look missing from the paks, as on an
// install that removed them ([debug] hide_costumes, docs/research.md). The
// pak platform file's FileExists, FileSize and OpenRead answer "no such
// file" for any path under a hidden folder, so the game's loader and
// FPackageName::DoesPackageExist see the same thing as on such an install.
// The paks themselves stay as they are.

#include "mod/image.h"

#include <string>

namespace sfv::mod {

// `folders`: character code and SkelMesh folder pairs, separated by spaces
// or commas ("Z32/06 Z41/05"). Empty: nothing goes in. False when the list
// has no valid pair or the pak file's table is not this build's.
bool PakHideInstall(const GameImage& image, const std::string& folders);
// Puts the pak file's table back (hot reload).
void PakHideRemove();

// How many lookups each hidden folder answered, for `pakhide`.
std::string PakHideStatus();

} // namespace sfv::mod
