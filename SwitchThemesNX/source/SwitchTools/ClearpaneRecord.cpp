// Added for Clearpane (2026-11-12): stage 5, see ClearpaneRecord.hpp.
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

	ClearpaneRecord::Entry ReadEntry(const json& e, const std::string& hash, const std::string& kind)
	{
		ClearpaneRecord::Entry out;
		out.Firmware = e.value("firmware", std::string());
		out.Hash = hash;
		out.Kind = kind;
		out.Complete = e.value("complete", false);
		out.AppVersion = e.value("app_version", std::string());
		for (const auto& f : e.at("files"))
			out.Files.push_back(ReadFile(f));
		// An unfinished install wrote no hashes; a finished one must have them all
		if (out.Complete)
			for (const auto& f : out.Files)
				if (f.Sha256.empty())
					throw std::runtime_error("the install record lists a file without its hash");
		return out;
	}

	bool SameFirmware(const ClearpaneRecord::Entry& e, const std::string& firmware, const std::string& hash)
	{
		if (!e.Hash.empty() && !hash.empty())
			return e.Hash == hash;
		return e.Firmware == firmware;
	}
}

std::string ClearpaneRecord::Lower(std::string s)
{
	for (auto& c : s)
		c = (char)((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
	return s;
}

ClearpaneRecord::Record ClearpaneRecord::Parse(const std::string& text, const std::string& oldHash)
{
	const json j = json::parse(text);
	const int format = j.value("format", 0);
	Record r;
	if (format == 1 || format == 2)
	{
		// Clearpane 0.3.0 / 0.4.0: one install, always the full set
		r.Entries.push_back(ReadEntry(j, Lower(oldHash), "full"));
	}
	else if (format == 3)
	{
		for (const auto& e : j.at("installs"))
		{
			const std::string kind = e.value("kind", std::string("full"));
			if (kind != "full" && kind != "parts")
				throw std::runtime_error("the install record names an unknown kind of install: " + kind);
			r.Entries.push_back(ReadEntry(e, Lower(e.value("hash", std::string())), kind));
		}
	}
	else
		throw std::runtime_error("the install record has an unknown format (" + std::to_string(format) + ")");
	return r;
}

std::string ClearpaneRecord::Serialize(const Record& r)
{
	json j;
	j["format"] = 3;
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
		json files = json::array();
		for (const auto& f : e.Files)
		{
			json jf;
			jf["path"] = f.Path;
			jf["size"] = f.Size;
			jf["sha256"] = f.Sha256;
			files.push_back(jf);
		}
		je["files"] = files;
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
	for (const auto& f : e.Files)
		kept.insert(f.Path);
	for (const auto& other : r.Entries)
		if (&other != &*it)
			for (const auto& f : other.Files)
				kept.insert(f.Path);
	for (const auto& f : it->Files)
		if (!kept.count(f.Path))
			dropped.push_back(f);

	*it = e;
	return dropped;
}

std::vector<std::string> ClearpaneRecord::Paths(const Record& r)
{
	std::vector<std::string> out;
	std::unordered_set<std::string> seen;
	for (const auto& e : r.Entries)
		for (const auto& f : e.Files)
			if (seen.insert(f.Path).second)
				out.push_back(f.Path);
	return out;
}

bool ClearpaneRecord::IsOurs(const Record& r, const std::string& path, const std::string& sha256)
{
	const std::string want = Lower(sha256);
	bool listed = false, hashed = false;
	for (const auto& e : r.Entries)
		for (const auto& f : e.Files)
		{
			if (f.Path != path)
				continue;
			listed = true;
			if (f.Sha256.empty())
				continue;
			hashed = true;
			if (f.Sha256 == want)
				return true;
		}
	return listed && !hashed;
}
