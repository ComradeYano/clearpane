// Added for Clearpane (2026-11-12): Linux tests for the parts-only install's animation edits (ClearpaneAnim) and the
// install record with one entry per firmware (ClearpaneRecord). The animation files are synthetic, built here in code
// with the layout scripts/anim_patch.py reads, so no Nintendo-format file is committed. Run: make -C SwitchThemesNX/test/clearpane
// 2026-12-23: the record's format 4, with each style's files apart.
#include "../../source/SwitchTools/ClearpaneAnim.hpp"
#include "../../source/SwitchTools/ClearpaneRecord.hpp"

#include <cstdio>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
	int failures = 0, checks = 0;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

	bool Throws(const std::function<void()>& f)
	{
		try
		{
			f();
		}
		catch (const std::exception&)
		{
			return true;
		}
		return false;
	}

	struct Buf
	{
		std::vector<uint8_t> d;
		size_t Pos() const { return d.size(); }
		void U8(uint8_t v) { d.push_back(v); }
		void U16(uint16_t v) { U8(v & 0xFF); U8(v >> 8); }
		void U32(uint32_t v) { for (int i = 0; i < 4; i++) U8((v >> (8 * i)) & 0xFF); }
		void F32(float f) { uint32_t u; std::memcpy(&u, &f, 4); U32(u); }
		void Str(const std::string& s, size_t len) { for (size_t i = 0; i < len; i++) U8(i < s.size() ? (uint8_t)s[i] : 0); }
		void Magic(const char* m) { for (int i = 0; i < 4; i++) U8((uint8_t)m[i]); }
		void Put32(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) d[at + i] = (v >> (8 * i)) & 0xFF; }
	};

	struct Offsets
	{
		size_t group;         // the pat1 group's name
		size_t rootName;      // pane entry N_Root's name
		size_t rootKeys;      // its FLVC [16] keys (2)
		size_t cardKeys;      // material entry M_Card's FLMC [3] keys (1)
	};

	// A little-endian FLAN with one pat1 group "G_Old" and a pai1 holding pane N_Root (FLVC target 16, hermite, keys at
	// frames 0 and 10) and material M_Card (FLMC target 3 hermite with 1 key, target 5 a step curve)
	std::vector<uint8_t> MakeBflan(Offsets* o = nullptr)
	{
		Buf b;
		b.Magic("FLAN"); b.U16(0xFEFF); b.U16(0x14); b.U32(0x08000000); b.U32(0); b.U16(2); b.U16(0);

		const size_t pat = b.Pos();
		b.Magic("pat1"); b.U32(0); b.U16(0); b.U16(1); b.U32(0); b.U32(0x20); b.U16(0); b.U16(10); b.U8(0); b.U8(0); b.U16(0);
		while (b.Pos() - pat < 0x20)
			b.U8(0);
		const size_t group = b.Pos();
		b.Str("G_Old", 0x24);
		b.Put32(pat + 4, (uint32_t)(b.Pos() - pat));

		const size_t pai = b.Pos();
		b.Magic("pai1"); b.U32(0); b.U16(10); b.U8(0); b.U8(0); b.U16(0); b.U16(2); b.U32(0x14);
		const size_t table = b.Pos();
		b.U32(0); b.U32(0);

		const size_t e1 = b.Pos();
		b.Put32(table, (uint32_t)(e1 - pai));
		b.Str("N_Root", 28); b.U8(1); b.U8(0); b.U16(0);
		const size_t e1tags = b.Pos();
		b.U32(0);
		const size_t t1 = b.Pos();
		b.Put32(e1tags, (uint32_t)(t1 - e1));
		b.Magic("FLVC"); b.U8(1); b.U8(0); b.U16(0);
		const size_t t1tracks = b.Pos();
		b.U32(0);
		const size_t k1 = b.Pos();
		b.Put32(t1tracks, (uint32_t)(k1 - t1));
		b.U8(0); b.U8(16); b.U8(2); b.U8(0); b.U16(2); b.U16(0); b.U32(12);
		const size_t rootKeys = b.Pos();
		b.F32(0); b.F32(0); b.F32(1.5f);
		b.F32(10); b.F32(255); b.F32(-2);

		const size_t e2 = b.Pos();
		b.Put32(table + 4, (uint32_t)(e2 - pai));
		b.Str("M_Card", 28); b.U8(1); b.U8(1); b.U16(0);
		const size_t e2tags = b.Pos();
		b.U32(0);
		const size_t t2 = b.Pos();
		b.Put32(e2tags, (uint32_t)(t2 - e2));
		b.Magic("FLMC"); b.U8(2); b.U8(0); b.U16(0);
		const size_t t2tracks = b.Pos();
		b.U32(0); b.U32(0);
		const size_t k2 = b.Pos();
		b.Put32(t2tracks, (uint32_t)(k2 - t2));
		b.U8(0); b.U8(3); b.U8(2); b.U8(0); b.U16(1); b.U16(0); b.U32(12);
		const size_t cardKeys = b.Pos();
		b.F32(0); b.F32(80); b.F32(4);
		const size_t k3 = b.Pos();
		b.Put32(t2tracks + 4, (uint32_t)(k3 - t2));
		b.U8(0); b.U8(5); b.U8(1); b.U8(0); b.U16(1); b.U16(0); b.U32(12);
		b.F32(0); b.F32(1);

		b.Put32(pai + 4, (uint32_t)(b.Pos() - pai));
		b.Put32(0x0C, (uint32_t)b.Pos());
		if (o)
			*o = { group, e1, rootKeys, cardKeys };
		return b.d;
	}

	float F32(const std::vector<uint8_t>& d, size_t at)
	{
		uint32_t u = (uint32_t)d[at] | ((uint32_t)d[at + 1] << 8) | ((uint32_t)d[at + 2] << 16) | ((uint32_t)d[at + 3] << 24);
		float f;
		std::memcpy(&f, &u, 4);
		return f;
	}

	std::string Name(const std::vector<uint8_t>& d, size_t at, size_t len)
	{
		size_t n = 0;
		while (n < len && d[at + n])
			n++;
		return std::string((const char*)&d[at], n);
	}

	ClearpaneAnim::Track Track(const std::string& pane, const std::string& tag, int target, std::vector<float> values, bool mat = false)
	{
		ClearpaneAnim::Track t;
		t.Anim = "anim/Test_In.bflan";
		t.Pane = pane;
		t.Tag = tag;
		t.Target = target;
		t.Values = std::move(values);
		t.Material = mat;
		return t;
	}

	void TestHold()
	{
		std::printf("hold\n");
		Offsets o;
		auto d = MakeBflan(&o);
		CHECK(ClearpaneAnim::Hold(d, Track("N_Root", "FLVC", 16, { 255 })) == 2);
		CHECK(F32(d, o.rootKeys + 0) == 0 && F32(d, o.rootKeys + 4) == 255 && F32(d, o.rootKeys + 8) == 0);
		CHECK(F32(d, o.rootKeys + 12) == 10 && F32(d, o.rootKeys + 16) == 255 && F32(d, o.rootKeys + 20) == 0);

		d = MakeBflan(&o);
		CHECK(ClearpaneAnim::Hold(d, Track("N_Root", "FLVC", 16, { 1, 2 })) == 2);
		CHECK(F32(d, o.rootKeys + 4) == 1 && F32(d, o.rootKeys + 16) == 2);

		const auto stock = MakeBflan(&o);
		d = stock;
		CHECK(Throws([&] { ClearpaneAnim::Hold(d, Track("N_Root", "FLVC", 16, { 1, 2, 3 })); }));
		CHECK(d == stock);
		CHECK(ClearpaneAnim::Hold(d, Track("N_Other", "FLVC", 16, { 1 })) == 0 && d == stock);
		CHECK(ClearpaneAnim::Hold(d, Track("N_Root", "FLPA", 16, { 1 })) == 0 && d == stock);
		CHECK(ClearpaneAnim::Hold(d, Track("N_Root", "FLVC", 15, { 1 })) == 0 && d == stock);
		CHECK(ClearpaneAnim::Hold(d, Track("M_Card", "FLMC", 3, { 219 })) == 0 && d == stock); // a material, not a pane
		CHECK(ClearpaneAnim::Hold(d, Track("M_Card", "FLMC", 3, { 219 }, true)) == 1);
		CHECK(F32(d, o.cardKeys + 4) == 219 && F32(d, o.cardKeys + 8) == 0);

		d = stock;
		CHECK(Throws([&] { ClearpaneAnim::Hold(d, Track("M_Card", "FLMC", 5, { 1 }, true)); })); // a step curve
		CHECK(d == stock);

		auto cut = std::vector<uint8_t>(stock.begin(), stock.begin() + (long)(stock.size() / 2));
		CHECK(Throws([&] { ClearpaneAnim::Hold(cut, Track("M_Card", "FLMC", 3, { 1 }, true)); }));
		auto big = stock;
		big[4] = 0xFE;
		big[5] = 0xFF;
		CHECK(Throws([&] { ClearpaneAnim::Hold(big, Track("N_Root", "FLVC", 16, { 1 })); }));
		std::vector<uint8_t> junk(64, 0xAB);
		CHECK(Throws([&] { ClearpaneAnim::Hold(junk, Track("N_Root", "FLVC", 16, { 1 })); }));
		auto loop = stock;
		loop[0x14 + 4] = 4; // a section that claims to be 4 bytes long
		loop[0x14 + 5] = loop[0x14 + 6] = loop[0x14 + 7] = 0;
		CHECK(Throws([&] { ClearpaneAnim::Hold(loop, Track("N_Root", "FLVC", 16, { 1 })); }));
	}

	void TestRetarget()
	{
		std::printf("retarget\n");
		Offsets o;
		const auto stock = MakeBflan(&o);
		auto d = stock;
		ClearpaneAnim::Retarget r;
		r.Anim = "anim/Test_In.bflan";
		r.Rename["N_Root"] = "P_BtnBase";
		r.Group = "G_ActiveFill";
		CHECK(ClearpaneAnim::Apply(d, r));
		CHECK(Name(d, o.rootName, 28) == "P_BtnBase");
		CHECK(Name(d, o.group, 0x24) == "G_ActiveFill");
		CHECK(d.size() == stock.size());

		d = stock;
		ClearpaneAnim::Retarget missing = r;
		missing.Rename = { { "P_Active", "P_BtnBase" } };
		CHECK(!ClearpaneAnim::Apply(d, missing) && d == stock); // the pane isn't there: nothing changes

		ClearpaneAnim::Retarget mat;
		mat.Rename = { { "M_Card", "M_Other" } }; // material entries aren't renamed (as anim_patch.py)
		CHECK(!ClearpaneAnim::Apply(d, mat) && d == stock);

		ClearpaneAnim::Retarget longGroup;
		longGroup.Group = std::string(0x24, 'G');
		CHECK(Throws([&] { ClearpaneAnim::Apply(d, longGroup); }) && d == stock);
		ClearpaneAnim::Retarget longName;
		longName.Rename = { { "N_Root", std::string(28, 'P') } };
		CHECK(Throws([&] { ClearpaneAnim::Apply(d, longName); }) && d == stock);
		longName.Rename = { { "N_Root", std::string(27, 'P') } };
		CHECK(ClearpaneAnim::Apply(d, longName) && Name(d, o.rootName, 28) == std::string(27, 'P'));

		CHECK(ClearpaneAnim::LayoutOf("anim/BtnNav_Root_Active.bflan") == "blyt/BtnNav_Root.bflyt");
		CHECK(ClearpaneAnim::LayoutOf("anim/NtfBtnNavAddChannel_UnFocusKey.bflan") == "blyt/NtfBtnNavAddChannel.bflyt");
		CHECK(ClearpaneAnim::LayoutOf("anim/Single.bflan").empty());
	}

	void TestParse()
	{
		std::printf("edit lists\n");
		const auto list = ClearpaneAnim::Parse(R"({
			"_about": "notes are skipped",
			"Tracks": [
				{ "anim": "anim/A_In.bflan", "pane": "N_Root", "tag": "FLVC", "target": 16, "value": 255 },
				{ "anim": "anim/A_In.bflan", "pane": "M_Card", "kind": "mat", "tag": "FLMC", "target": 3, "value": [80, 180] }
			],
			"Retarget": [
				{ "anim": "anim/B_Active.bflan", "group": "G_ActiveFill", "rename": { "P_Active": "P_BtnBase" } },
				{ "anim": "anim/B_FocusKey.bflan", "rename": { "P_BtnBase": "P_BtnDecideKey" } }
			]
		})");
		CHECK(list.Tracks.size() == 2 && list.Retargets.size() == 2);
		CHECK(!list.Tracks[0].Material && list.Tracks[0].Values.size() == 1 && list.Tracks[0].Values[0] == 255);
		CHECK(list.Tracks[1].Material && list.Tracks[1].Values.size() == 2 && list.Tracks[1].Values[1] == 180);
		CHECK(list.Retargets[0].Group == "G_ActiveFill" && list.Retargets[0].Rename.at("P_Active") == "P_BtnBase");
		CHECK(list.Retargets[1].Group.empty());
		CHECK(Throws([] { ClearpaneAnim::Parse(R"({"Tracks": [{"anim": "a", "pane": "p", "tag": "FLVC", "target": 1, "value": 1, "kind": "x"}]})"); }));
		CHECK(Throws([] { ClearpaneAnim::Parse(R"({"Tracks": [{"anim": "a", "pane": "p", "tag": "FLV", "target": 1, "value": 1}]})"); }));
		CHECK(Throws([] { ClearpaneAnim::Parse(R"({"Retarget": [{"anim": "a"}]})"); }));
		CHECK(Throws([] { ClearpaneAnim::Parse("not json"); }));
	}

	ClearpaneRecord::Entry Entry(const std::string& fw, const std::string& hash, const std::string& kind,
		std::vector<ClearpaneRecord::File> files, bool complete = true)
	{
		ClearpaneRecord::Entry e;
		e.Firmware = fw;
		e.Hash = hash;
		e.Kind = kind;
		e.Complete = complete;
		e.AppVersion = "0.5.0";
		e.Files = std::move(files);
		return e;
	}

	void TestRecord()
	{
		std::printf("record\n");
		// Clearpane 0.4.0's record: one install at the top level
		const auto old = ClearpaneRecord::Parse(R"({"format": 2, "app": "Clearpane", "firmware": "21.0.0", "complete": true,
			"guard": true, "files": [{"path": "sdmc:/a", "size": 1, "sha256": "AA"},
			{"path": "sdmc:/fade/old.ips", "size": 2, "sha256": "bb"}]})", "F6B2");
		CHECK(old.Entries.size() == 1);
		CHECK(old.Entries[0].Firmware == "21.0.0" && old.Entries[0].Hash == "f6b2" && old.Entries[0].Kind == "full");
		CHECK(old.Entries[0].Complete && old.Entries[0].Files.size() == 2 && old.Entries[0].Files[0].Sha256 == "aa");

		// Install again for the same firmware after a rename: the old file drops out
		auto rec = old;
		auto dropped = ClearpaneRecord::Replace(rec, Entry("21.0.0", "f6b2", "full",
			{ { "sdmc:/a", 1, "aa" }, { "sdmc:/fade/new.ips", 2, "bb" } }));
		CHECK(rec.Entries.size() == 1 && dropped.size() == 1 && dropped[0].Path == "sdmc:/fade/old.ips" && dropped[0].Sha256 == "bb");

		// Parts for another firmware: added beside it, nothing dropped
		dropped = ClearpaneRecord::Replace(rec, Entry("test", "clearpanetest", "parts",
			{ { "sdmc:/a", 1, "cc" }, { "sdmc:/parts-only", 3, "dd" } }));
		CHECK(rec.Entries.size() == 2 && dropped.empty());
		CHECK(ClearpaneRecord::Find(rec, "test", "CLEARPANETEST") == &rec.Entries[1]);
		CHECK(ClearpaneRecord::Find(rec, "21.0.0", "f6b2") == &rec.Entries[0]);
		CHECK(ClearpaneRecord::Find(rec, "22.0.0", "ffff") == nullptr);

		// A path both firmwares write: either install's file is ours
		CHECK(ClearpaneRecord::IsOurs(rec, "sdmc:/a", "AA"));
		CHECK(ClearpaneRecord::IsOurs(rec, "sdmc:/a", "cc"));
		CHECK(!ClearpaneRecord::IsOurs(rec, "sdmc:/a", "ee"));
		CHECK(!ClearpaneRecord::IsOurs(rec, "sdmc:/unlisted", "aa"));

		// A dropped path another firmware still lists stays
		auto rec2 = rec;
		dropped = ClearpaneRecord::Replace(rec2, Entry("test", "clearpanetest", "parts", { { "sdmc:/parts-only", 3, "dd" } }));
		CHECK(dropped.empty()); // sdmc:/a is still 21.0.0's

		// An unfinished install has no hashes: its files count as ours
		auto unfinished = rec;
		ClearpaneRecord::Replace(unfinished, Entry("22.0.0", "1234", "parts", { { "sdmc:/new", 4, "" } }, false));
		CHECK(ClearpaneRecord::IsOurs(unfinished, "sdmc:/new", "anything"));

		// Every path once, in order
		const auto paths = ClearpaneRecord::Paths(rec);
		CHECK(paths.size() == 3 && paths[0] == "sdmc:/a" && paths[1] == "sdmc:/fade/new.ips" && paths[2] == "sdmc:/parts-only");

		// Format 4 round trip
		const auto again = ClearpaneRecord::Parse(ClearpaneRecord::Serialize(rec), "");
		CHECK(again.Entries.size() == 2);
		CHECK(again.Entries[1].Firmware == "test" && again.Entries[1].Hash == "clearpanetest" && again.Entries[1].Kind == "parts");
		CHECK(again.Entries[1].AppVersion == "0.5.0" && again.Entries[1].Files[1].Size == 3);
		CHECK(ClearpaneRecord::Serialize(again) == ClearpaneRecord::Serialize(rec));

		// Old records without a known hash match by firmware
		const auto noHash = ClearpaneRecord::Parse(R"({"format": 1, "firmware": "21.0.0", "complete": false,
			"files": [{"path": "sdmc:/a", "size": 1, "sha256": ""}]})", "");
		CHECK(noHash.Entries.size() == 1 && noHash.Entries[0].Hash.empty() && !noHash.Entries[0].Complete);
		CHECK(ClearpaneRecord::Find(noHash, "21.0.0", "f6b2") == &noHash.Entries[0]);

		CHECK(Throws([] { ClearpaneRecord::Parse(R"({"format": 9})", ""); }));
		CHECK(Throws([] { ClearpaneRecord::Parse(R"({"format": 2, "firmware": "x", "complete": true, "files": [{"path": "p", "size": 1}]})", ""); }));
		CHECK(Throws([] { ClearpaneRecord::Parse(R"({"format": 3, "installs": [{"kind": "other", "files": []}]})", ""); }));
		CHECK(Throws([] { ClearpaneRecord::Parse("{", ""); }));
	}

	void TestStyles()
	{
		std::printf("record with two styles\n");
		const std::string home = "sdmc:/atmosphere/contents/0100000000001000/";
		const std::string set = home + "romfs/lyt/Set.szs", added = home + "romfs/lyt/New.szs", version = home + "version_hash.bin";
		CHECK(ClearpaneRecord::IsStyleFile(set) && ClearpaneRecord::IsStyleFile(version));
		CHECK(!ClearpaneRecord::IsStyleFile(home + "fsmitm.flag"));
		CHECK(!ClearpaneRecord::IsStyleFile("sdmc:/atmosphere/contents/0100000000000811/romfs/nintendo_udsg-r_std_003.bfttf"));
		CHECK(!ClearpaneRecord::IsStyleFile("sdmc:/atmosphere/exefs_patches/clearpane_fade/0100000000001000.ips"));

		// 1.0.0's record: its one style reads as dark
		const auto old = ClearpaneRecord::Parse(R"({"format": 3, "app": "Clearpane", "guard": true, "installs": [
			{"firmware": "21.0.0", "hash": "F6B2", "kind": "full", "complete": true, "app_version": "1.0.0", "files": [
			{"path": "sdmc:/atmosphere/contents/0100000000001000/romfs/lyt/Set.szs", "size": 1, "sha256": "AA"},
			{"path": "sdmc:/atmosphere/contents/0100000000001000/version_hash.bin", "size": 64, "sha256": "bb"},
			{"path": "sdmc:/font", "size": 2, "sha256": "cc"}]}]})", "");
		CHECK(old.Entries.size() == 1 && old.Entries[0].Files.size() == 1 && old.Entries[0].Styles.size() == 1);
		CHECK(old.Entries[0].Styles.at("dark").size() == 2 && ClearpaneRecord::FileCount(old.Entries[0]) == 3);

		// Two styles over it: a file both list counts twice, its path once, and either style's hash is ours
		auto e = Entry("21.0.0", "f6b2", "full", { { "sdmc:/font", 2, "cc" } });
		e.Styles["dark"] = { { set, 1, "aa" }, { added, 1, "dd" } };
		e.Styles["light"] = { { set, 1, "ee" }, { added, 1, "ff" } };
		auto rec = old;
		auto dropped = ClearpaneRecord::Replace(rec, e);
		CHECK(rec.Entries.size() == 1 && dropped.size() == 1 && dropped[0].Path == version && dropped[0].Sha256 == "bb");
		CHECK(ClearpaneRecord::FileCount(rec.Entries[0]) == 5);
		const auto paths = ClearpaneRecord::Paths(rec);
		CHECK(paths.size() == 3 && paths[0] == "sdmc:/font" && paths[1] == set && paths[2] == added);
		CHECK(ClearpaneRecord::IsOurs(rec, set, "aa") && ClearpaneRecord::IsOurs(rec, set, "EE"));
		CHECK(!ClearpaneRecord::IsOurs(rec, set, "dd") && !ClearpaneRecord::IsOurs(rec, version, "bb"));

		const auto again = ClearpaneRecord::Parse(ClearpaneRecord::Serialize(rec), "");
		CHECK(again.Entries.size() == 1 && again.Entries[0].Files.size() == 1 && again.Entries[0].Styles.size() == 2);
		CHECK(again.Entries[0].Styles.at("light")[1].Path == added && again.Entries[0].Styles.at("light")[1].Sha256 == "ff");
		CHECK(ClearpaneRecord::Serialize(again) == ClearpaneRecord::Serialize(rec));

		// Dropping an archive drops it in both styles
		dropped = ClearpaneRecord::Replace(rec, Entry("21.0.0", "f6b2", "full", { { "sdmc:/font", 2, "cc" } }));
		CHECK(dropped.size() == 4 && dropped[0].Path == set && dropped[3].Path == added);

		CHECK(Throws([] { ClearpaneRecord::Parse(R"({"format": 4, "installs": [{"files": []}]})", ""); })); // no styles
		CHECK(Throws([] { ClearpaneRecord::Parse(R"({"format": 4, "installs": [{"files": [], "styles": {"blue": []}}]})", ""); }));
		const std::string noHash = R"({"format": 4, "installs": [{"complete": true, "files": [],
			"styles": {"dark": [{"path": "p", "size": 1}]}}]})";
		CHECK(Throws([&] { ClearpaneRecord::Parse(noHash, ""); }));
	}
}

int main()
{
	TestHold();
	TestRetarget();
	TestParse();
	TestRecord();
	TestStyles();
	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
