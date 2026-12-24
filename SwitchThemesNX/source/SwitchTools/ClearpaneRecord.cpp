// Added for Clearpane (2026-11-12): stage 5, see ClearpaneRecord.hpp. 1.1.0 (2026-12-23): format 4, each style's files.
#include "ClearpaneRecord.hpp"
#include "../SwitchThemesCommon/json.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

using json = nlohmann::json;

namespace
{
	ClearpaneRecord::File ReadFile(const json& f)
	{
		ClearpaneRecord::File out;
		out.Path = f.at("path").get<std::string>();
		out.Size = f.value("size", (uint64_t)0);
		out.Sha256 = ClearpaneRecord::Lower(f.value("sha256", std::string()));
		return out;
	}

	json WriteFiles(const std::vector<ClearpaneRecord::File>& files)
	{
		json out = json::array();
		for (const auto& f : files)
		{
			json jf;
			jf["path"] = f.Path;
			jf["size"] = f.Size;
			jf["sha256"] = f.Sha256;
			out.push_back(jf);
		}
		return out;
	}

	// Calls f for every file of an entry: the shared ones, then each style's
	template <typename F>
	void ForEachFile(const ClearpaneRecord::Entry& e, F f)
	{
		for (const auto& x : e.Files)
			f(x);
		for (const auto& style : e.Styles)
			for (const auto& x : style.second)
				f(x);
	}

	ClearpaneRecord::Entry ReadEntry(const json& e, const std::string& hash, const std::string& kind, bool styles)
	{
		ClearpaneRecord::Entry out;
		out.Firmware = e.value("firmware", std::string());
		out.Hash = hash;
		out.Kind = kind;
		out.Complete = e.value("complete", false);
		out.AppVersion = e.value("app_version", std::string());
		for (const auto& f : e.at("files"))
		{
			auto file = ReadFile(f);
			// Up to format 3 one list held everything, and the one style was dark
			if (!styles && ClearpaneRecord::IsStyleFile(file.Path))
				out.Styles["dark"].push_back(std::move(file));
			else
				out.Files.push_back(std::move(file));
		}
		if (styles)
		{
			for (const auto& [style, files] : e.at("styles").items())
			{
				if (!ClearpaneRecord::IsStyle(style))
					throw std::runtime_error("the install record names an unknown style: " + style);
				auto& list = out.Styles[style];
				for (const auto& f : files)
					list.push_back(ReadFile(f));
			}
		}
		// An unfinished install wrote no hashes; a finished one must have them all
		if (out.Complete)
			ForEachFile(out, [](const ClearpaneRecord::File& f) {
				if (f.Sha256.empty())
					throw std::runtime_error("the install record lists a file without its hash");
			});
		return out;
	}

	bool SameFirmware(const ClearpaneRecord::Entry& e, const std::string& firmware, const std::string& hash)
	{
		if (!e.Hash.empty() && !hash.empty())
			return e.Hash == hash;
		return e.Firmware == firmware;
	}

	bool EndsWith(const std::string& s, const std::string& end)
	{
		return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
	}
}

std::string ClearpaneRecord::Lower(std::string s)
{
	for (auto& c : s)
		c = (char)((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
	return s;
}

bool ClearpaneRecord::IsStyle(const std::string& name)
{
	return name == "dark" || name == "light";
}

bool ClearpaneRecord::IsStyleFile(const std::string& path)
{
	if (path.find("/atmosphere/contents/") == std::string::npos)
		return false;
	return EndsWith(path, "/version_hash.bin") || (path.find("/romfs/lyt/") != std::string::npos && EndsWith(path, ".szs"));
}

ClearpaneRecord::Record ClearpaneRecord::Parse(const std::string& text, const std::string& oldHash)
{
	const json j = json::parse(text);
	const int format = j.value("format", 0);
	Record r;
	if (format == 1 || format == 2)
	{
		// Clearpane 0.3.0 / 0.4.0: one install, always the full set
		r.Entries.push_back(ReadEntry(j, Lower(oldHash), "full", false));
	}
	else if (format == 3 || format == 4)
	{
		for (const auto& e : j.at("installs"))
		{
			const std::string kind = e.value("kind", std::string("full"));
			if (kind != "full" && kind != "parts")
				throw std::runtime_error("the install record names an unknown kind of install: " + kind);
			r.Entries.push_back(ReadEntry(e, Lower(e.value("hash", std::string())), kind, format == 4));
		}
	}
	else
		throw std::runtime_error("the install record has an unknown format (" + std::to_string(format) + ")");
	return r;
}

std::string ClearpaneRecord::Serialize(const Record& r)
{
	json j;
	j["format"] = 4;
	j["app"] = "Clearpane";
	j["guard"] = true;
	json installs = json::array();
	for (const auto& e : r.Entries)
	{
		json je;
		je["firmware"] = e.Firmware;
		je["hash"] = e.Hash;
		je["kind"] = e.Kind;
		je["complete"] = e.Complete;
		je["app_version"] = e.AppVersion;
		je["files"] = WriteFiles(e.Files);
		json styles = json::object();
		for (const auto& [style, files] : e.Styles)
			styles[style] = WriteFiles(files);
		je["styles"] = styles;
		installs.push_back(je);
	}
	j["installs"] = installs;
	return j.dump(1) + "\n";
}

const ClearpaneRecord::Entry* ClearpaneRecord::Find(const Record& r, const std::string& firmware, const std::string& hash)
{
	for (const auto& e : r.Entries)
		if (SameFirmware(e, firmware, Lower(hash)))
			return &e;
	return nullptr;
}

std::vector<ClearpaneRecord::File> ClearpaneRecord::Replace(Record& r, const Entry& e)
{
	std::vector<File> dropped;
	auto it = std::find_if(r.Entries.begin(), r.Entries.end(),
		[&](const Entry& x) { return SameFirmware(x, e.Firmware, e.Hash); });
	if (it == r.Entries.end())
	{
		r.Entries.push_back(e);
		return dropped;
	}

	std::unordered_set<std::string> kept;
	const auto keep = [&](const File& f) { kept.insert(f.Path); };
	ForEachFile(e, keep);
	for (const auto& other : r.Entries)
		if (&other != &*it)
			ForEachFile(other, keep);
	ForEachFile(*it, [&](const File& f) {
		if (!kept.count(f.Path))
			dropped.push_back(f);
	});

	*it = e;
	return dropped;
}

std::vector<std::string> ClearpaneRecord::Paths(const Record& r)
{
	std::vector<std::string> out;
	std::unordered_set<std::string> seen;
	for (const auto& e : r.Entries)
		ForEachFile(e, [&](const File& f) {
			if (seen.insert(f.Path).second)
				out.push_back(f.Path);
		});
	return out;
}

size_t ClearpaneRecord::FileCount(const Entry& e)
{
	size_t n = 0;
	ForEachFile(e, [&](const File&) { n++; });
	return n;
}

bool ClearpaneRecord::IsOurs(const Record& r, const std::string& path, const std::string& sha256)
{
	const std::string want = Lower(sha256);
	bool listed = false, hashed = false, matches = false;
	for (const auto& e : r.Entries)
		ForEachFile(e, [&](const File& f) {
			if (f.Path != path)
				return;
			listed = true;
			if (f.Sha256.empty())
				return;
			hashed = true;
			matches |= f.Sha256 == want;
		});
	return matches || (listed && !hashed);
}
