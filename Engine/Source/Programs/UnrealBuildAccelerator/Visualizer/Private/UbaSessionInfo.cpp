// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaSessionInfo.h"

namespace uba
{
	void ParseSessionInfo(StringView text, Vector<SessionInfoField>& fields)
	{
		auto trim = [](StringView value) {
			u32 first = 0, end = value.count;
			while (first < end && (value.data[first] == ' ' || value.data[first] == '\t')) ++first;
			while (end > first && (value.data[end - 1] == ' ' || value.data[end - 1] == '\t')) --end;
			return TString(value.data + first, end - first);
		};
		auto add = [&](StringView name, StringView value) { TString v = trim(value); if (!v.empty()) fields.push_back({TString(name.data, name.count), std::move(v)}); };
		struct Key { const tchar* prefix; const tchar* name; };
		const Key keys[] = {{TC("CPU:"), TC("CPU")}, {TC("Mem:"), TC("Memory")}, {TC("Cas:"), TC("Cache")}, {TC("Zone:"), TC("Zone")}, {TC("Host:"), TC("Host")}, {TC("AWS:"), TC("AWS instance")}};
		for (u32 begin = 0; begin < text.count;)
		{
			u32 end = begin;
			while (end < text.count && text.data[end] != ',') ++end;
			TString part = trim(StringView(text.data + begin, end - begin));
			begin = end + 1;
			if (part.empty()) continue;
			struct Field { u32 position; const Key* key; };
			Vector<Field> found;
			for (u32 i = 0; i < part.size(); ++i)
				if (i == 0 || part[i - 1] == ' ' || part[i - 1] == '\t')
					for (auto& key : keys)
						if (StringView(part.data() + i, u32(part.size()) - i).StartsWith(ToView(key.prefix))) { found.push_back({i, &key}); break; }
			if (!found.empty())
			{
				if (found[0].position) add(TCV("Details"), StringView(part.data(), found[0].position));
				for (size_t i = 0; i < found.size(); ++i)
				{
					u32 first = found[i].position + u32(TStrlen(found[i].key->prefix));
					u32 last = i + 1 < found.size() ? found[i + 1].position : u32(part.size());
					TString value = trim(StringView(part.data() + first, last - first));
					if (value.empty()) { add(TCV("Details"), StringView(part.data() + found[i].position, last - found[i].position)); continue; }
					if (TCV("AWS:").Equals(found[i].key->prefix))
					{
						auto space = value.find(' ');
						if (space != TString::npos) { add(ToView(found[i].key->name), ToView(value.substr(0, space))); add(TCV("Capacity"), ToView(value.substr(space + 1))); continue; }
					}
					add(ToView(found[i].key->name), value);
				}
			}
			else if (part == TC("SentryEnabled")) add(TCV("Sentry"), TCV("Enabled"));
			else if (part == TC("NativeSock") || part == TC("MsQuic")) add(TCV("Transport"), part);
			else if (part == TC("Encrypted")) add(TCV("Encryption"), TCV("Enabled"));
			else if (ToView(part).StartsWith(TCV("Linux")) || ToView(part).StartsWith(TCV("Win")) || ToView(part).StartsWith(TCV("Mac"))) add(TCV("Platform"), part);
			else add(TCV("Details"), part);
		}
	}
}
