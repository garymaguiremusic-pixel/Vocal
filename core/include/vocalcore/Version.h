#pragma once

namespace vc
{
// Bump when the saved format of plug-in state or the ARA archive changes,
// and add a migration step in state/Migration.cpp.
inline constexpr unsigned kStateFormatVersion = 1;
inline constexpr char kStateMagic[4] = { 'V', 'O', 'C', 'L' };
} // namespace vc
