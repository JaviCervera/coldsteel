#pragma once

#include <irrString.h>

irr::core::stringc RealDir(const irr::core::stringc &dir);
irr::core::stringc BinPath();
irr::core::stringc BinDir();
bool IsDir(const irr::core::stringc &path);
