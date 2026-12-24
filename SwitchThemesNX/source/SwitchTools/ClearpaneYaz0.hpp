// Added for Clearpane (2026-12-23): 1.1.0 writes two styles, twice the archives to compress (about 90 MB), so the search
// for repeated bytes goes through a hash table instead of comparing each position with all 1,215 bytes before it.
#pragma once
#include <cstdint>
#include <vector>

namespace ClearpaneYaz0
{
	// The same bytes as Yaz0::Compress(data, 3, align), which is how NXThemes Installer compresses themes (the Linux tests
	// compare the two)
	std::vector<uint8_t> Compress(const std::vector<uint8_t>& data, int align);
}
