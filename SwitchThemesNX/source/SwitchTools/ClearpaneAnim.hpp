// Added for Clearpane (2026-11-12): stage 5, the theme's animation edits, applied on the console to the running
// firmware's own animations. The parts-only install ships these edit lists instead of whole animations, so no
// Nintendo keyframes are shipped. The operations are those of scripts/anim_patch.py in the theme project:
//   - hold a track: every key of a hermite track set to one value (or one value per key), slope 0;
//   - retarget: rename pane entries, and replace the animation's single group.
// The edits change values and fixed-size names in place, never a file's size or layout.
// Plain C++ and nlohmann/json, no libnx: the same code runs in the Linux tests (test/clearpane/).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ClearpaneAnim
{
	struct Track
	{
		std::string Anim;          // the animation's file in the archive, e.g. "anim/BgNml_In.bflan"
		std::string Pane;          // the pane's name, or the material's name when Material
		bool Material = false;     // a material track (pai1 entry kind 1: FLMC, FLTS ...) instead of a pane track
		std::string Tag;           // "FLPA", "FLVC", "FLMC" ...
		int Target = 0;            // the track's target index within the tag
		std::vector<float> Values; // one value for every key, or one value per key
	};

	struct Retarget
	{
		std::string Anim;
		std::map<std::string, std::string> Rename; // pane entries to rename: old name -> new name
		std::string Group;                          // the new name of the animation's single group ("": unchanged)
	};

	struct EditList
	{
		std::vector<Track> Tracks;
		std::vector<Retarget> Retargets;
	};

	// Reads an edit list (the "Tracks" and "Retarget" arrays of anims.json; keys starting with "_" are notes).
	// Throws std::exception on a list it can't read.
	EditList Parse(const std::string& json);

	// Sets the keys of every track in the animation that matches t. Returns how many keys it set; 0 when the
	// animation has no such track (nothing changed). Throws std::exception, leaving the file unchanged, when the file
	// isn't a little-endian BFLAN, a matching track isn't a hermite curve, or the values don't fit its keys.
	int Hold(std::vector<uint8_t>& bflan, const Track& t);

	// Renames the pane entries and replaces the group. Changes the file only when every rename and the group were
	// found (as anim_patch.py requires) and returns true; returns false, unchanged, otherwise. Throws std::exception,
	// unchanged, when the file can't be read or a name is too long.
	bool Apply(std::vector<uint8_t>& bflan, const Retarget& r);

	// The layout an animation belongs to, by Nintendo's naming ("anim/BtnNav_Root_Active.bflan" ->
	// "blyt/BtnNav_Root.bflyt"); "" when the name has no '_'
	std::string LayoutOf(const std::string& anim);
}
