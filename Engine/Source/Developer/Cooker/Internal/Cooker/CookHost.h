// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Containers/StringFwd.h"
#include "CoreTypes.h"
#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/UniquePtr.h"

class FArchive;
class FJsonObject;
class FName;
class ITargetPlatform;
class UClass;
class UObject;
class UPackage;
struct FAssetData;
struct FGuid;
struct FSavePackageArgs;
struct FSavePackageResultStruct;
namespace UE::Cook { class FCookDependency; }
namespace UE::Cook { class IAssetRegistryGeneratorHost; }
namespace UE::Cook { class IMPCollector; }
namespace UE::Cook { class ICookInfo; }
namespace UE::Cook { struct FPackageCookRule; }
namespace UE::Tasks { template<typename ResultType> class TTask; }

namespace UE::Cook
{

/** A cook-on-the-fly client's request to recompile shaders. The host reads it and compiles it; the server only schedules it. */
class IShaderRecompileRequest
{
public:
	virtual ~IShaderRecompileRequest() = default;

	/** Game thread only. */
	virtual void Recompile(const FString& OutputDirectory) = 0;
	/** Writes what Recompile produced, in the format the client reads. */
	virtual void WriteResult(FArchive& Ar) = 0;
};

/** What the cook server needs from the process it cooks in. The editor implements it. */
class ICookHost
{
public:
	virtual ~ICookHost() = default;

	virtual void SkipShaderCompilation(bool bSkip) = 0;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) = 0;
	virtual bool IsCompilingShaders() const = 0;
	virtual int32 GetNumRemainingShaderJobs() const = 0;
	virtual void ProcessAsyncShaderResults(float TimeSlice) = 0;
	virtual void OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads) = 0;
	virtual const FGuid& GetMaterialShaderMapDDCGuid() const = 0;
	virtual const FGuid& GetGlobalShaderMapDDCGuid() const = 0;
	virtual void WriteShaderStats() = 0;
	virtual TSharedPtr<FJsonObject> GetShaderCompilerStats() const = 0;
	virtual FString GetAbsoluteShaderDebugInfoDirectory() const = 0;
	/** Compiles the platform's global shaders, all of them or only the changed ones, and saves them into OutputDirectory. */
	virtual void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) = 0;
	virtual TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) = 0;
	/** Recompiles the shaders whose source changed. Returns whether any did. */
	virtual bool RecompileChangedShaders(const FString& PlatformName) = 0;
	/** Takes the arguments of the ShaderPipelineCacheTools commandlet and returns its exit code. */
	virtual int32 RunShaderPipelineCacheTools(const FString& Args) = 0;
	/** Sends the shader compiler stats of a multiprocess cook from the workers to the director. The caller registers and owns it. */
	virtual IMPCollector* CreateShaderStatsCollector(bool bDirector) = 0;
	/** MetadataDirectories is parallel to TargetPlatforms. */
	virtual void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) = 0;

	/** PackageScope is called, possibly from other threads, when work for a package starts (true) and ends (false). */
	virtual void ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope) = 0;
	virtual void TickCookObjects(float DeltaSeconds, bool bCookComplete) = 0;

	virtual bool IsMapClass(const UClass* Class) const = 0;
	virtual void LoadMapListFromIni(const FString& Section, TArray<FString>& OutMaps) = 0;
	/** The map asset in the package, or null. The functions below take what this returns. */
	virtual UObject* FindMap(UPackage* Package) = 0;
	virtual void FixupLoadedMap(UObject* Map) = 0;
	virtual void CollectMapTilesToCook(UObject* Map, TArray<FString>& OutPackages) = 0;

	/** Returns whether EndMapValidation has to be called. */
	virtual bool BeginMapValidation(UObject* Map) = 0;
	virtual void CheckMap(UObject* Map) = 0;
	virtual void EndMapValidation(UObject* Map) = 0;

	/** Prepares a map for the saves of one platform. Returns whether EndMapSaves has to be called, with bOutForced. */
	virtual bool BeginMapSaves(UObject* Map, bool& bOutForced) = 0;
	virtual void EndMapSaves(UObject* Map, bool bForced) = 0;

	virtual FSavePackageResultStruct SavePackage(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) = 0;
	virtual UE::Tasks::TTask<FSavePackageResultStruct> SavePackageAsync(UPackage* Package, UObject* Asset, const TCHAR* Filename, const FSavePackageArgs& SaveArgs) = 0;

	/** The game's cook rules. The editor forwards them to the asset manager. */
	virtual bool VerifyCanCookPackage(ICookInfo* CookInfo, FName PackageName, bool bLogError) const = 0;
	virtual bool ShouldCookForPlatform(const UPackage* Package, const ITargetPlatform* TargetPlatform) const = 0;
	virtual bool ShouldCookForPlatformBeforeLoad(FName PackageName, uint32 PackageFlags, const ITargetPlatform* TargetPlatform) const = 0;
	virtual void ModifyCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) = 0;
	virtual void ModifyDLCCook(ICookInfo& CookInfo, TMap<FName, FPackageCookRule>& InOutRules) = 0;
	virtual void ModifyDLCBasePackages(const ITargetPlatform* TargetPlatform, TArray<FName>& InOutPackages, TSet<FName>& OutPackagesToClearResults) const = 0;
	virtual void ModifyCookReferences(FName PackageName, TArray<FName>& OutReferences) = 0;
	virtual bool HandleCookCommand(FStringView Token) = 0;
	/** The legacy game delegate. Returns whether anything is bound to it. */
	virtual bool BroadcastModifyCookDelegate(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TArray<FName>& InOutPackagesToCook, TArray<FName>& InOutPackagesToNeverCook) = 0;

	/** Declares the packages that compiling the blueprints in Package depends on. Game thread only. */
	virtual void AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies) = 0;

	/** Finds the project's packages matching a filename wildcard, without engine and localized packages. */
	virtual bool FindProjectPackages(const FString& Wildcard, bool bMapsOnly, bool bNoDeveloperPackages, TArray<FString>& OutFilenames) = 0;

	/** Relative to the project or DLC directory. */
	virtual const FString& GetCachedEditorThumbnailsFilename() const = 0;
	virtual void SaveEditorThumbnails(const FString& Filename, TArray<FAssetData>& Assets) = 0;

	virtual void ExecDeferredCommands() = 0;
	virtual void ExecConsoleCommand(const TCHAR* Command) = 0;
	virtual FString GetCookWorkerExecutablePath() const = 0;
	/** Whether an editor with UI started this cook process. */
	virtual bool WasLaunchedByEditor() const = 0;

	virtual IAssetRegistryGeneratorHost& GetAssetRegistryGeneratorHost() = 0;
};

} // namespace UE::Cook
