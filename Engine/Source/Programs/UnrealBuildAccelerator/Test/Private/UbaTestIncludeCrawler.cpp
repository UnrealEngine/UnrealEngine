// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaIncludeCrawler.h"
#include "UbaDirectoryIterator.h"
#include "UbaLogger.h"

namespace uba
{
	bool TestIncludeCrawler(LoggerWithWriter& logger, const StringBufferBase& rootDir)
	{
#if 0 // Commented out for now because of hard coded paths below

		WorkManagerImpl workManager(128);

		IncludeCrawler crawler(logger, workManager);

		auto CreateFileFunc = [&](const StringView& fileName, const IncludeCrawler::AccessFileFunc& func)
			{
				FileAccessor fa(logger, fileName.data);
				if (!fa.OpenMemoryRead())
					return false;
				return func(fa.GetData(), fa.GetSize());
			};

		auto FileExistsFunc = [&](const StringView& fileName, u32& outAttr)
			{
				return FileExists(logger, fileName.data, nullptr, &outAttr);
			};

		auto TraverseFilesFunc = [&](const StringView& path, const IncludeCrawler::FileFunc& fileFunc)
			{
				TraverseDir(logger, path, [&](const DirectoryEntry& entry)
					{
						StringBuffer<> name;
						name.Append(entry.name, entry.nameLen);
						if (CaseInsensitiveFs)
							name.MakeLower();
						fileFunc(name, IsDirectory(entry.attributes));
					});

			};

		crawler.Init(FileExistsFunc, TraverseFilesFunc);

		const tchar app[] = TC("c:\\sdk\\AutoSDK\\HostWin64\\Win64\\LLVM\\18.1.8\\bin\\clang-cl.exe");
		const tchar rsp[] = TC("e:\\dev\\fn\\Engine\\Intermediate\\Build\\Win64\\x64\\BlankProgram\\Development\\Core\\Module.Core.1.cpp.obj.rsp");
		//const tchar rsp[] = TC("e:\\dev\\fn\\engine\\plugins\\experimental\\geometrycollectionplugin\\intermediate\\build\\win64\\x64\\unrealeditor\\development\\geometrycollectionnodes\\module.geometrycollectionnodes.3.cpp.obj.rsp");
		//const tchar rsp[] = TC("e:\\dev\\fn\\Engine\\Plugins\\Runtime\\MeshModelingToolset\\Intermediate\\Build\\Win64\\x64\\UnrealEditor\\Development\\ModelingComponents\\Module.ModelingComponents.3.cpp.obj.rsp");
		//const tchar rsp[] = TC("e:\\dev\\fn\\Engine\\Intermediate\\Build\\Win64\\x64\\UnrealEditor\\Development\\AnimGraphRuntime\\Module.AnimGraphRuntime.3.cpp.obj.rsp");

		auto rules = GetApplicationRules()[10].rules;
		crawler.Add(rsp, TC("e:\\dev\\fn\\Engine\\Source"), CreateFileFunc, [](StringBufferBase&) { return true; }, app, rules);

		workManager.FlushWork();
#endif
		return true;
	}
}