// Added for Clearpane (2026-11-12): stage 5, see ClearpaneAnim.hpp. A port of scripts/anim_patch.py's freeze() and
// retarget() (theme project) with bounds checks: a damaged or unexpected file throws instead of being read past its end.
//
// BFLAN, as anim_patch.py reads it (little-endian; offsets are relative to the structure named):
//   header: "FLAN", byte order mark 0xFEFF at 4, header size u16 at 6, section count u16 at 0x10
//   section: magic[4], size u32
//   pat1: group count u16 at 0x0A, group names offset u32 at 0x10 (0x24 bytes per name)
//   pai1: entry count u16 at 0x0E, entry offset table u32 at 0x10 (u32 per entry, from the section start)
//   entry: name[28], tag count u8 at 28, kind u8 at 29 (0 pane, 1 material), tag offsets u32 at 32 (from the entry)
//   tag: magic[4], track count u8 at 4, track offsets u32 at 8 (from the tag)
//   track: target u8 at 1, curve u8 at 2 (2 = hermite), key count u16 at 4, keys offset u32 at 8 (from the track);
//          hermite keys are 12 bytes: frame f32, value f32, slope f32
#include "ClearpaneAnim.hpp"
#include "../SwitchThemesCommon/json.hpp"

#include <cstring>
#include <stdexcept>

namespace
{
	struct Bytes
	{
		std::vector<uint8_t>& d;

		void Need(uint64_t at, uint64_t len) const
		{
			if (at > d.size() || len > d.size() - at)
				throw std::runtime_error("the animation file is shorter than its tables say");
		}
		uint8_t U8(uint64_t at) const { Need(at, 1); return d[at]; }
		uint16_t U16(uint64_t at) const { Need(at, 2); return (uint16_t)(d[at] | (d[at + 1] << 8)); }
		uint32_t U32(uint64_t at) const
		{
			Need(at, 4);
			return (uint32_t)d[at] | ((uint32_t)d[at + 1] << 8) | ((uint32_t)d[at + 2] << 16) | ((uint32_t)d[at + 3] << 24);
		}
		void F32(uint64_t at, float v)
		{
			Need(at, 4);
			uint32_t u;
			std::memcpy(&u, &v, 4);
			for (int i = 0; i < 4; i++)
				d[at + i] = (uint8_t)(u >> (8 * i));
		}
		std::string Magic(uint64_t at) const { Need(at, 4); return std::string((const char*)&d[at], 4); }
		// A fixed-size name field: the bytes up to the first 0
		std::string Name(uint64_t at, uint64_t len) const
		{
			Need(at, len);
			size_t n = 0;
			while (n < len && d[at + n])
				n++;
			return std::string((const char*)&d[at], n);
		}
		void SetName(uint64_t at, uint64_t len, const std::string& s)
		{
			if (s.size() >= len)
				throw std::runtime_error("the name " + s + " is too long for its field");
			Need(at, len);
			std::memset(&d[at], 0, len);
			std::memcpy(&d[at], s.data(), s.size());
		}
	};

	// Calls fn(section start, magic) for each section of the BFLAN
	template <typename F>
	void Sections(const Bytes& b, F fn)
	{
		if (b.d.size() < 0x14 || std::memcmp(b.d.data(), "FLAN", 4) != 0)
			throw std::runtime_error("not an animation file (FLAN)");
		if (b.U16(4) != 0xFEFF)
			throw std::runtime_error("a big-endian animation file");
		uint64_t pos = b.U16(6);
		const uint16_t count = b.U16(0x10);
		for (uint16_t i = 0; i < count; i++)
		{
			const uint32_t size = b.U32(pos + 4);
			if (size < 8)
				throw std::runtime_error("a damaged animation section");
			fn(pos, b.Magic(pos));
			pos += size;
		}
	}

	// Calls fn(entry offset) for each entry of a pai1 section
	template <typename F>
	void Entries(const Bytes& b, uint64_t pai1, F fn)
	{
		const uint16_t n = b.U16(pai1 + 0x0E);
		const uint32_t table = b.U32(pai1 + 0x10);
		for (uint16_t e = 0; e < n; e++)
			fn(pai1 + b.U32(pai1 + table + 4ull * e));
	}
}

ClearpaneAnim::EditList ClearpaneAnim::Parse(const std::string& text)
{
	const auto j = nlohmann::json::parse(text);
	EditList list;
	if (j.contains("Tracks"))
	{
		for (const auto& t : j.at("Tracks"))
		{
			Track tr;
			tr.Anim = t.at("anim").get<std::string>();
			tr.Pane = t.at("pane").get<std::string>();
			tr.Tag = t.at("tag").get<std::string>();
			tr.Target = t.at("target").get<int>();
			const std::string kind = t.value("kind", std::string("pane"));
			if (kind != "pane" && kind != "mat")
				throw std::runtime_error("unknown track kind " + kind);
			tr.Material = kind == "mat";
			const auto& v = t.at("value");
			if (v.is_array())
				for (const auto& x : v)
					tr.Values.push_back(x.get<float>());
			else
				tr.Values.push_back(v.get<float>());
			if (tr.Values.empty() || tr.Tag.size() != 4)
				throw std::runtime_error("a track without values, or with a tag that isn't 4 letters");
			list.Tracks.push_back(std::move(tr));
		}
	}
	if (j.contains("Retarget"))
	{
		for (const auto& r : j.at("Retarget"))
		{
			Retarget rt;
			rt.Anim = r.at("anim").get<std::string>();
			rt.Group = r.value("group", std::string());
			if (r.contains("rename"))
				for (const auto& [from, to] : r.at("rename").items())
					rt.Rename[from] = to.get<std::string>();
			if (rt.Rename.empty() && rt.Group.empty())
				throw std::runtime_error("a retarget that changes nothing");
			list.Retargets.push_back(std::move(rt));
		}
	}
	return list;
}

int ClearpaneAnim::Hold(std::vector<uint8_t>& bflan, const Track& t)
{
	if (t.Values.empty())
		throw std::runtime_error("a track without values");
	std::vector<uint8_t> work = bflan; // changed only when every matching track went through
	Bytes b{ work };
	const uint8_t kind = t.Material ? 1 : 0;
	int changed = 0;
	Sections(b, [&](uint64_t pos, const std::string& magic) {
		if (magic != "pai1")
			return;
		Entries(b, pos, [&](uint64_t eo) {
			if (b.U8(eo + 29) != kind || b.Name(eo, 28) != t.Pane)
				return;
			const uint8_t tags = b.U8(eo + 28);
			for (uint8_t ti = 0; ti < tags; ti++)
			{
				const uint64_t to = eo + b.U32(eo + 32 + 4ull * ti);
				if (b.Magic(to) != t.Tag)
					continue;
				const uint8_t tracks = b.U8(to + 4);
				for (uint8_t k = 0; k < tracks; k++)
				{
					const uint64_t ko = to + b.U32(to + 8 + 4ull * k);
					if (b.U8(ko + 1) != t.Target)
						continue;
					if (b.U8(ko + 2) != 2)
						throw std::runtime_error(t.Pane + " " + t.Tag + " [" + std::to_string(t.Target) + "] isn't a hermite curve");
					const uint16_t keys = b.U16(ko + 4);
					const uint64_t first = ko + b.U32(ko + 8);
					if (t.Values.size() != 1 && t.Values.size() != (size_t)keys)
						throw std::runtime_error(t.Pane + " " + t.Tag + " has " + std::to_string(keys) + " keys, " +
							std::to_string(t.Values.size()) + " values given");
					for (uint16_t i = 0; i < keys; i++)
					{
						const uint64_t at = first + 12ull * i;
						b.F32(at + 4, t.Values.size() == 1 ? t.Values[0] : t.Values[i]);
						b.F32(at + 8, 0.0f);
						changed++;
					}
				}
			}
		});
	});
	if (changed)
		bflan.swap(work);
	return changed;
}

bool ClearpaneAnim::Apply(std::vector<uint8_t>& bflan, const Retarget& r)
{
	std::vector<uint8_t> work = bflan;
	Bytes b{ work };
	size_t done = 0;
	Sections(b, [&](uint64_t pos, const std::string& magic) {
		if (magic == "pat1" && !r.Group.empty())
		{
			const uint16_t groups = b.U16(pos + 0x0A);
			if (groups != 1)
				throw std::runtime_error(r.Anim + " has " + std::to_string(groups) +
					" groups; only an animation with one group can be retargeted");
			b.SetName(pos + b.U32(pos + 0x10), 0x24, r.Group);
			done++;
		}
		if (magic == "pai1" && !r.Rename.empty())
		{
			Entries(b, pos, [&](uint64_t eo) {
				if (b.U8(eo + 29) != 0)
					return;
				const auto it = r.Rename.find(b.Name(eo, 28));
				if (it == r.Rename.end())
					return;
				b.SetName(eo, 28, it->second);
				done++;
			});
		}
	});
	if (done != r.Rename.size() + (r.Group.empty() ? 0 : 1))
		return false;
	bflan.swap(work);
	return true;
}

std::string ClearpaneAnim::LayoutOf(const std::string& anim)
{
	const size_t slash = anim.find_last_of('/');
	std::string name = anim.substr(slash == std::string::npos ? 0 : slash + 1);
	const size_t dot = name.find_last_of('.');
	if (dot != std::string::npos)
		name = name.substr(0, dot);
	const size_t us = name.find_last_of('_');
	if (us == std::string::npos || us == 0)
		return "";
	return "blyt/" + name.substr(0, us) + ".bflyt";
}
