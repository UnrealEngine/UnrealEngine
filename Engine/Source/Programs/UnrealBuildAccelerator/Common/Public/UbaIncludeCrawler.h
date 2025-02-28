// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaApplicationRules.h"
#include "UbaFileAccessor.h"
#include "UbaPathUtils.h"
#include "UbaProcessUtils.h"
#include "UbaWorkManager.h"

// Note
// IncludeCrawler is quite Unreal specific. It might work in different environments but is based on using response (.rsp) files.
// It does parse some defines to figure out custom paths but code should also work without this
// Ideally it should be a full fledged preprocessor parser but that would also not make it possible to run this in parallel

namespace uba
{
	class IncludeCrawler
	{
	public:
		inline IncludeCrawler(Logger& logger, WorkManager& workManager);

		using FileExistsFunc = Function<bool(const StringView& fileName, u32& outAttr)>;
		using FileFunc = Function<void(const StringView& file, bool isDirectory)>;
		using TraverseFilesFunc = Function<void(const StringView& path, const FileFunc& fileFunc)>;

		using AccessFileFunc = Function<bool(const void* data, u64 dataSize)>;
		using DevirtualizePathFunc = Function<bool(StringBufferBase& inOut)>;
		using CreateFileFunc = Function<bool(const StringView& fileName, const AccessFileFunc& func)>;

		inline void Init(FileExistsFunc&& fileExistsFunc, TraverseFilesFunc&& traverseFilesFunc);
		inline bool Add(const tchar* rsp, const tchar* workDir, CreateFileFunc&& func, DevirtualizePathFunc&& devirtualizePathFunc, const tchar* app = nullptr, const ApplicationRules* rules = nullptr);

		Logger& m_logger;
		WorkManager& m_workManager;

		Futex m_codeFilesHandledLock;
		struct HandledFile { Futex lock; bool handled = false; };
		UnorderedMap<StringKey, HandledFile> m_codeFilesHandled;

		Futex m_pchLookupLock;
		struct Pch { Futex lock; bool handled = false; UnorderedSet<StringKey> files; };
		UnorderedMap<StringKey, Pch> m_pchLookup;

		struct IncludeRoot
		{
			TString path;
			BloomFilter bloomFilter;
		};

		struct Instance
		{
			TString application;
			TString rsp;
			TString workDir;
			TString platform;
			TString compiledPlatform;
			TString overriddenPlatformName;
			TString builtinIncludesDir;
			bool platformIsExtension = false;
			bool usePch = false;
			CreateFileFunc createFileFunc;
			DevirtualizePathFunc devirtualizePathFunc;
			Vector<IncludeRoot> includeRoots;
			Pch* pch = nullptr;
		};

		Futex m_instancesLock;
		List<Instance> m_instances;
		Futex m_builtIncludesHandledLock;
		UnorderedSet<u32> m_builtIncludesHandled;
		FileExistsFunc m_fileExistsFunc;
		TraverseFilesFunc m_traverseFilesFunc;

		struct CodeFile { TString path; bool hasPch = false; };
		using CodeFiles = List<CodeFile>;

		inline bool ParseRsp(Instance& instance, const tchar* rsp, CodeFiles& outCodeFiles);
		inline bool ParseRsp2(Instance& instance, const void* data, u64 dataSize, const tchar* rsp, CodeFiles& outCodeFiles);
		inline bool ParsePch(Pch& pch, Instance& instance, const void* data, u64 dataSize);
		inline bool ParseCodeFile(Instance& instance, const StringView& codeFile, bool parseDefines);
		inline bool ParseCodeFile2(Instance& instance, const void* data, u64 dataSize, const StringView& codeFile, bool parseDefines);
		inline bool HandleInclude(Instance& instance, const StringView& rootPath, const StringView& include, const StringView& codeFile, bool parseDefines);
	};


	IncludeCrawler::IncludeCrawler(Logger& logger, WorkManager& workManager)
	:	m_logger(logger)
	,	m_workManager(workManager)
	{
	}

	void IncludeCrawler::Init(FileExistsFunc&& fileExistsFunc, TraverseFilesFunc&& traverseFilesFunc)
	{
		m_fileExistsFunc = std::move(fileExistsFunc);
		m_traverseFilesFunc = std::move(traverseFilesFunc);
	}

	bool IncludeCrawler::Add(const tchar* rsp, const tchar* workDir, CreateFileFunc&& createFileFunc, DevirtualizePathFunc&& devirtualizePathFunc, const tchar* app, const ApplicationRules* rules)
	{
		SCOPED_FUTEX(m_instancesLock, lock);
		Instance& instance = m_instances.emplace_back();
		lock.Leave();

		instance.application = app;
		instance.rsp = rsp;
		instance.workDir = workDir;
		if (CaseInsensitiveFs)
			ToLower(instance.workDir.data());
		if (instance.workDir.back() != PathSeparator)
			instance.workDir += PathSeparator;
		instance.createFileFunc = std::move(createFileFunc);
		instance.devirtualizePathFunc = std::move(devirtualizePathFunc);

		m_workManager.AddWork([this, &instance, rules](const WorkContext& context)
			{
				CodeFiles codeFiles;
				if (!ParseRsp(instance, instance.rsp.c_str(), codeFiles))
					return;

				for (auto& cf : codeFiles)
				{
					if (instance.usePch && cf.hasPch)
					{
						// Note, clang is always reading all the individual files that has been stored in the pch to validate content..
						// So this code path is not implemented for clang.. if -fno-validate-ast-input-files-content is added we can implement this path
						StringBuffer<> fixedFile;
						FixPath(cf.path.c_str(), instance.workDir.data(), instance.workDir.size(), fixedFile);

						StringKey pchKey = ToStringKeyLower(fixedFile);

						SCOPED_FUTEX(m_pchLookupLock, lock);
						Pch& pch = m_pchLookup[pchKey];
						lock.Leave();

						SCOPED_FUTEX(pch.lock, lock2);
						if (!pch.handled)
						{
							fixedFile.Append(TC(".dep.json"));
							instance.createFileFunc(fixedFile, [&](const void* data, u64 dataSize)
							{
								return ParsePch(pch, instance, data, dataSize);
							});
							pch.handled = true;
						}
						instance.pch = &pch;
					}
					else
					{
						ParseCodeFile(instance, cf.path, instance.platform.empty());
						if (instance.platform.empty())
						{
							if (!instance.overriddenPlatformName.empty())
								instance.platform = instance.overriddenPlatformName;
							else
								instance.platform = instance.compiledPlatform;
						}
					}
				}

				if (rules && !instance.builtinIncludesDir.empty())
				{
					SCOPED_FUTEX(m_builtIncludesHandledLock, lock);
					bool shouldHandle = m_builtIncludesHandled.insert(rules->index).second;
					lock.Leave();
					if (shouldHandle)
					{
						StringBuffer<> fixedPath;
						FixPath(instance.builtinIncludesDir.c_str(), instance.workDir.data(), instance.workDir.size(), fixedPath);
						if (!instance.devirtualizePathFunc(fixedPath))
							m_logger.Info(TC("Failed to devirtualize path %s found in builtin includes"), fixedPath.data);
						if (CaseInsensitiveFs)
							fixedPath.MakeLower();
						fixedPath.Append(PathSeparator);
						StringBuffer<> codeFilePath(fixedPath);
						m_traverseFilesFunc(fixedPath, [&](const StringView& file, bool isDirectory)
							{
								if (isDirectory)
									return;
								codeFilePath.Resize(fixedPath.count).Append(file);
								m_workManager.AddWork([this, &instance, codeFile = TString(codeFilePath.data)](const WorkContext& context)
									{
										instance.createFileFunc(codeFile, [&](const void* data, u64 dataSize) { return true; });
									}, 1, TC("Crawler"), ColorWork);
							});
					}
				}

			}, 1, TC("Crawler"), ColorWork);
		return true;
	}

	bool IncludeCrawler::ParseRsp(Instance& instance, const tchar* rsp, CodeFiles& outCodeFiles)
	{
		StringBuffer<> fixedPath;
		FixPath(rsp, instance.workDir.data(), instance.workDir.size(), fixedPath);
		if (!instance.devirtualizePathFunc(fixedPath))
			m_logger.Info(TC("Failed to devirtualize path %s in %s"), fixedPath.data, rsp);
		if (CaseInsensitiveFs)
			fixedPath.MakeLower();
		return instance.createFileFunc(fixedPath, [&](const void* data, u64 dataSize)
			{
				return ParseRsp2(instance, data, dataSize, rsp, outCodeFiles);
			});
	}

	bool IncludeCrawler::ParseRsp2(Instance& instance, const void* data, u64 dataSize, const tchar* rsp, CodeFiles& outCodeFiles)
	{
		StringBuffer<> prevArg;

		auto AddCodeFile = [&](const tchar* file, bool pushFront, bool hasPch)
			{
				StringBuffer<> fixedPath2;
				FixPath(file, instance.workDir.data(), instance.workDir.size(), fixedPath2);
				if (!instance.devirtualizePathFunc(fixedPath2))
					m_logger.Info(TC("Failed to devirtualize path %s in %s"), fixedPath2.data, rsp);

				if (CaseInsensitiveFs)
					fixedPath2.MakeLower();
				if (pushFront)
					outCodeFiles.push_front({TString(fixedPath2.data), hasPch});
				else
					outCodeFiles.push_back({TString(fixedPath2.data), hasPch});
			};

		auto AddRoot = [&](const tchar* path)
			{
				StringBuffer<> fixedPath2;
				FixPath(path, instance.workDir.data(), instance.workDir.size(), fixedPath2);
				if (!instance.devirtualizePathFunc(fixedPath2))
					m_logger.Info(TC("Failed to devirtualize path %s in %s"), fixedPath2.data, rsp);
				if (CaseInsensitiveFs)
					fixedPath2.MakeLower();
				fixedPath2.EnsureEndsWithSlash();

				BloomFilter bloomFilter;
				m_traverseFilesFunc(fixedPath2, [&](const StringView& file, bool isDirectory)
					{
						bloomFilter.Add(ToStringKey(file));
					});
				if (!bloomFilter.IsEmpty())
					instance.includeRoots.push_back({TString(fixedPath2.data), bloomFilter});
			};


		ParseArguments((const char*)data, dataSize, [&](const char* arg, u32 argLen)
			{
				StringBuffer<> sb;
				sb.Append(arg, argLen);
				if (sb[0] == '-')
				{
					prevArg.Clear();
					if (sb.StartsWith(TC("-isystem"), false))
						AddRoot(sb.data + 8);
					else if (sb.StartsWith(TC("-I"), false))
						AddRoot(sb.data + 2);
					else if (sb.StartsWith(TC("-resource-dir"), false))
					{
						instance.builtinIncludesDir = sb.data + 14;
						instance.builtinIncludesDir += TC("/include");
					}
					else
					{
						constexpr const tchar* optionsWithArg[] = 
						{
							TC("-D"),
							TC("-x"),
							TC("-o"),
							TC("-include"),
							TC("-include-pch"),
							TC("-vctoolsdir"),
							TC("-Xclang"),
							TC("-target"),
							TC("-arch"),
						};

						for (auto option : optionsWithArg)
						{
							if (!sb.Equals(option, false))
								continue;
							prevArg = sb;
							break;
						}
					}
				}
				else if (sb[0] == '/')
				{
					if (sb.StartsWith(TC("/FI")))
					{
						// Check if there is a precompiled header deps file
						StringBuffer<> fixedFile;
						FixPath(sb.data + 3, instance.workDir.data(), instance.workDir.size(), fixedFile);
						if (!instance.devirtualizePathFunc(fixedFile))
							m_logger.Info(TC("Failed to devirtualize path %s in %s"), fixedFile.data, rsp);

						if (CaseInsensitiveFs)
							fixedFile.MakeLower();

						StringKey key = ToStringKey(fixedFile);
						SCOPED_FUTEX(m_codeFilesHandledLock, lock);
						auto insres = m_codeFilesHandled.try_emplace(key);
						lock.Leave();

						HandledFile& handledFile = insres.first->second;
						SCOPED_FUTEX(handledFile.lock, fileLock);
						if (!handledFile.handled)
						{
							handledFile.handled = true;

							fixedFile.Append(TC(".pch"));

							u32 attributes = 0;
							bool hasPch = m_fileExistsFunc(fixedFile, attributes);
							AddCodeFile(sb.data + 3, true, hasPch);
						}

						prevArg.Clear();
					}
					else if (sb.StartsWith(TC("/Yu")))
					{
						instance.usePch = true;
					}
					else
					{
						prevArg = sb;
					}
				}
				else if (sb[0] == '@')
				{
					ParseRsp(instance, sb.data + 1, outCodeFiles);
				}
				else
				{
					if (prevArg.Equals(TC("/I")) || prevArg.Equals(TC("/imsvc")) || prevArg.Equals(TC("/external:I")))
						AddRoot(sb.data);
					if (prevArg.Equals(TC("-include"), false))
					{
						if (!sb.EndsWith(TC(".gch")))
							AddCodeFile(sb.data, true, false);
					}
					else if (prevArg.IsEmpty())
						AddCodeFile(sb.data, false, false);
					prevArg.Clear();
				}
			});
		return true;
	}

	bool IncludeCrawler::ParsePch(Pch& pch, Instance& instance, const void* data, u64 dataSize)
	{
		auto AddHandled = [&](const StringView& str)
			{
				StringBuffer<> fullPath;
				FixPath(str.data, nullptr, 0, fullPath);
				//instance.devirtualizePathFunc(fullPath); // These paths are never virtual
				if (CaseInsensitiveFs)
					fullPath.MakeLower();
				StringKey key = ToStringKey(fullPath);
				pch.files.insert(key);
			};

		StringBuffer<> line;
		char lastChar = 0;

		const char* it = (const char*)data;
		const char* end = it + dataSize;
		for (; it != end; lastChar = *it, ++it)
		{
			if ((line.count == 0 && (*it == ' ' || *it == '\t')) || *it == '\r')
				continue;
			if (*it == '\\' && lastChar == ' ') // Remove the "dir \dir" extra space in clang deps files
			{
				line.Resize(line.count - 1);
				if (line[line.count-1] != ':')
					AddHandled(line);
				line.Clear();
				continue;
			}
			
			if (*it == '\n')
			{
				if (line.count > 3 && !line.Contains(TC("\":")))
				{
					AddHandled(line);
				}
				line.Clear();
				continue;
			}

			if (*it == ' ' && lastChar == '\\')
				--line.count;
			line.Append(*it);
		}
		return true;
	}

	bool IncludeCrawler::ParseCodeFile(Instance& instance, const StringView& codeFile, bool parseDefines)
	{
		return instance.createFileFunc(codeFile, [&](const void* data, u64 dataSize)
			{
				return ParseCodeFile2(instance, data, dataSize, codeFile, parseDefines);
			});
	}

	bool IncludeCrawler::ParseCodeFile2(Instance& instance, const void* data, u64 dataSize, const StringView& codeFile, bool parseDefines)
	{
		const char* it = (const char*)data;
		const char* end = it + dataSize;
		bool hasNonSpace = false;

		while (it < end)
		{
			if (*it == '#' && !hasNonSpace)
			{
				++it;
				while (*it == ' ' || *it == '\t')
					++it;

				if (strncmp(it, "include", 7) == 0)
				{
					it += 7;
					while (*it == ' ' || *it == '\t')
						++it;
					StringBuffer<> include;
					bool isQuote = false;

					if (*it == '\"')
					{
						++it;
						const char* includeStart = it;
						const char* includeEnd = strchr(it, '\"');
						it = includeEnd + 1;
						include.Append(includeStart, u32(includeEnd - includeStart));
						isQuote =true;
					}
					else if (*it == '<')
					{
						++it;
						const char* includeStart = it;
						const char* includeEnd = strchr(it, '>');
						it = includeEnd + 1;
						include.Append(includeStart, u32(includeEnd - includeStart));
					}
					else
					{
						const char* defineBegin = it;
						const char* defineEnd = nullptr;
						const char* argBegin = nullptr;
						const char* argEnd = nullptr;

						while (it < end)
						{
							if (*it == '\r' || *it == '\n')
							{
								if (!defineEnd)
									defineEnd = it;
								break;
							}
							else if (*it == ' ' || *it == '\t')
							{
								if (!defineEnd)
									defineEnd = it;
							}
							else if (*it == '(')
							{
								defineEnd = it;
								argBegin = it + 1;
							}
							else if (*it == ')')
							{
								argEnd = it;
								break;
							}
							else if (!argBegin && defineEnd)
								break;
							++it;
						}

						u32 defineLen = u32(defineEnd - defineBegin);
						if (argBegin)
						{
							if (strncmp(defineBegin, "UE_INLINE_GENERATED_CPP_BY_NAME", defineLen) == 0)
							{
								include.Append(argBegin, u32(argEnd - argBegin)).Append(TC(".gen.cpp"));
							}
							else if (strncmp(defineBegin, "COMPILED_PLATFORM_HEADER", defineLen) == 0)
							{
								if (!instance.platform.empty())
								{
									if (!instance.platformIsExtension)
										include.Append(instance.platform).Append(PathSeparator);
									include.Append(instance.platform).Append(argBegin, u32(argEnd - argBegin));
								}
							}
						}
						else if (defineBegin)
						{
							if (strncmp(defineBegin, "PER_MODULE_INLINE_FILE", defineLen) == 0)
							{
								include.Append(TC("HAL/PerModuleInline.inl")); // TODO: This is not correct.. need revisit
							}
						}
					}

					if (!include.IsEmpty())
					{
						include.MakeLower().FixPathSeparators();
						auto work = 
						[this, &instance, isQuote, include2 = TString(include.data), codeFile2 = TString(codeFile.data), parseDefines](const WorkContext& context)
							{
								if (isQuote)
								{
									StringBuffer<> localDir;
									if (const tchar* lastSeparator = TStrrchr(codeFile2.c_str(), PathSeparator))
										if (HandleInclude(instance, localDir.Append(codeFile2.c_str(), lastSeparator - codeFile2.c_str() + 1), include2, codeFile2, parseDefines))
											return;
								}

								StringKey fileKey;
								if (const tchar* firstSeparator = TStrchr(include2.c_str(), PathSeparator))
									fileKey = ToStringKey(include2.c_str(), (firstSeparator - include2.c_str()));
								else
									fileKey = ToStringKey(include2);

								for (auto& root : instance.includeRoots)
								{
									if (root.bloomFilter.IsGuaranteedMiss(fileKey))
										continue;
									if (HandleInclude(instance, root.path, include2, codeFile2, parseDefines))
										return;
								}

							};
						if (parseDefines)
						{
							TrackWorkScope tws;
							work({tws});
						}
						else
							m_workManager.AddWork(work, 1, TC("Crawler"), ColorWork);
					}
				}
				else if (parseDefines && strncmp(it, "define", 6) == 0)
				{
					it += 6;

					auto parseDefine = [&](const char* define, u32 defineLength, TString& out)
						{
							if (strncmp(it, define, defineLength) != 0)
								return false;
							it += defineLength;
							while (it < end && (*it == '\t' || *it == ' '))
								++it;
							const char* platformBegin = it;
							while (it < end && *it != '\t' && *it != ' ' && *it != '\r' && *it != '\n')
								++it;
							out.assign(platformBegin, it);
							return true;
						};

					while (*it == ' ' || *it == '\t')
						++it;
					TString platformIsExtension;
					if (parseDefine("UBT_COMPILED_PLATFORM", 21, instance.compiledPlatform))
					{}
					else if (parseDefine("OVERRIDE_PLATFORM_HEADER_NAME", 29, instance.overriddenPlatformName))
					{}
					else if (parseDefine("PLATFORM_IS_EXTENSION", 21, platformIsExtension))
					{
						instance.platformIsExtension = platformIsExtension != TC("0");
					}
				}
			}
			else if (*it == '\n')
			{
				hasNonSpace = false;
			}
			else if (*it != ' ' && *it != '\t')
			{
				hasNonSpace = true;
			}
			++it;
		}

		return true;
	}

	bool IncludeCrawler::HandleInclude(Instance& instance, const StringView& rootPath, const StringView& include, const StringView& codeFile, bool parseDefines)
	{
		StringBuffer<> fullPath;
		FixPath(include.data, rootPath.data, rootPath.count, fullPath);
		if (IsAbsolutePath(include.data))
			if (!instance.devirtualizePathFunc(fullPath))
				m_logger.Info(TC("Failed to devirtualize include path %s in %s"), fullPath.data, codeFile.data);

		if (CaseInsensitiveFs)
			fullPath.MakeLower();

		u32 attributes = 0;
		if (!m_fileExistsFunc(fullPath, attributes))
			return false;
		if (IsDirectory(attributes))
			return false;

		{
			StringKey key = ToStringKey(fullPath);
			if (instance.pch)
			{
				SCOPED_FUTEX_READ(instance.pch->lock, lock);
				if (instance.pch->files.find(key) != instance.pch->files.end())
					return true;
			}
			SCOPED_FUTEX(m_codeFilesHandledLock, lock);
			if (!m_codeFilesHandled.try_emplace(key).second)
				return true;
		}

		ParseCodeFile(instance, fullPath, parseDefines);
		return true;
	}
}
