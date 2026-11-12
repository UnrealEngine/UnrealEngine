// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookDiagnostics.h"

#include "Algo/Sort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/RingBuffer.h"
#include "Cooker/CookGenerationHelper.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookTypes.h"
#include "CookOnTheSide/CookLog.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

class ITargetPlatform;

namespace UE::Cook
{

struct FPackageReferenceAndPropertyChain
{
	FName PackageName;
	TArray<FProperty*, TInlineAllocator<1>> Properties;
};
/**
 * From a passed in export, collects referenced exports and imports, and stores the property chain
 * that references each import.
 */
class FWhyImportedCollector : public FArchiveUObject
{
public:
	explicit FWhyImportedCollector(UPackage* InRootPackage)
		: RootPackage(InRootPackage)
	{
		ArIsObjectReferenceCollector = true;
		SetIsSaving(true);
		SetIsPersistent(true);
	}

	void Reset() override
	{
		Exports.Reset();
		Imports.Reset();
	}
	virtual FArchive& operator<<(UObject*& Obj) override
	{
		if (Obj)
		{
			UPackage* Package = Obj->GetPackage();
			if (Package == RootPackage)
			{
				Exports.Add(Obj);
			}
			else
			{
				Imports.Add(FPackageReferenceAndPropertyChain{ Package->GetFName(), ConvertSerializedPropertyChain() });
			}
		}
		return *this;
	}
	virtual FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FName Package = Value.GetLongPackageFName();
		if (Package != RootPackage->GetFName() && !Package.IsNone())
		{
			Imports.Add(FPackageReferenceAndPropertyChain{ Package, ConvertSerializedPropertyChain() });
		}
		return *this;
	}

	TArray<FProperty*, TInlineAllocator<1>> ConvertSerializedPropertyChain()
	{
		TArray<FProperty*, TInlineAllocator<1>> Result;
		const FArchiveSerializedPropertyChain* Chain = GetSerializedPropertyChain();
		if (Chain && Chain->GetNumProperties())
		{
			Result.Reserve(Chain->GetNumProperties());
			for (int32 Index = 0; Index < Chain->GetNumProperties(); ++Index)
			{
				Result.Add(Chain->GetPropertyFromRoot(Index));
			}
		}
		return Result;
	}

public:
	UPackage* RootPackage;
	TArray<UObject*> Exports;
	TArray<FPackageReferenceAndPropertyChain> Imports;
};

[[maybe_unused]] static TMap<FName, TMap<UObject*, TArray<FProperty*, TInlineAllocator<1>>>> FindExportsUsingPackageName(UPackage* Package)
{
	// Serialize all referenced exports in the source package and record all the packages each one
	// references. Store those references in a reverse map from referenced package to Object+PropertyChain.
	TMap<FName, TMap<UObject*, TArray<FProperty*, TInlineAllocator<1>>>> ExportsUsingPackageName;

	TSet<UObject*> Exports;
	TRingBuffer<UObject*> ExportsQueue;
	ForEachObjectWithPackage(Package, [&Exports, &ExportsQueue](UObject* Object)
		{
			if (Object->HasAnyFlags(RF_Public))
			{
				bool bAlreadyExists;
				Exports.Add(Object, &bAlreadyExists);
				if (!bAlreadyExists)
				{
					ExportsQueue.Add(Object);
				}
			}
			return true;
		});
	FWhyImportedCollector Collector(Package);
	while (!ExportsQueue.IsEmpty())
	{
		UObject* Export = ExportsQueue.PopFrontValue();
		Export->Serialize(Collector);
		for (UObject* Dependency : Collector.Exports)
		{
			bool bAlreadyExists;
			Exports.Add(Dependency, &bAlreadyExists);
			if (!bAlreadyExists)
			{
				ExportsQueue.Add(Dependency);
			}
		}
		for (FPackageReferenceAndPropertyChain& ImportChain : Collector.Imports)
		{
			TArray<FProperty*, TInlineAllocator<1>>& ExistingChain
				= ExportsUsingPackageName.FindOrAdd(ImportChain.PackageName).FindOrAdd(Export);
			if (ExistingChain.IsEmpty())
			{
				ExistingChain = MoveTemp(ImportChain.Properties);
			}
		}
		Collector.Reset();
	}
	return ExportsUsingPackageName;
}

[[maybe_unused]] static TArray<UClass*> GetClassesInPackageSortedByImportance(UPackage* Package)
{
	enum class EClassPriority
	{
		PrimaryUAsset,
		Asset,
		Public,
		Private,
		Count,
	};
	TMap<UClass*, EClassPriority> ObjectClasses;
	FName PackageLeafName = FName(*FPaths::GetBaseFilename(Package->GetName(), true /* bRemovePath */));
	ForEachObjectWithPackage(Package, [&ObjectClasses, PackageLeafName](UObject* Object)
		{
			UClass* Class = Object->GetClass();
			EClassPriority NewPriority = EClassPriority::Private;
			if (Object->IsAsset())
			{
				NewPriority = Object->GetFName() == PackageLeafName ? EClassPriority::PrimaryUAsset : EClassPriority::Asset;
			}
			else
			{
				NewPriority = Object->HasAnyFlags(RF_Public) ? EClassPriority::Public : EClassPriority::Private;
			}
			EClassPriority& OldPriority = ObjectClasses.FindOrAdd(Class, NewPriority);
			OldPriority = static_cast<EClassPriority>(FMath::Min(static_cast<int32>(OldPriority), static_cast<int32>(NewPriority)));
			return true;
		});
	ObjectClasses.ValueSort([](EClassPriority A, EClassPriority B)
		{
			if (A != B)
			{
				return (int32)A < (int32)B;
			}
			return false;
		});
	TArray<UClass*> ClassArray;
	ObjectClasses.GetKeys(ClassArray);
	return ClassArray;
}

const TCHAR* LexToString(UE::Cook::EIncrementallyModifiedReason Reason)
{
	static_assert(static_cast<int>(EIncrementallyModifiedReason::Count) == 7);
	switch (Reason)
	{
	case EIncrementallyModifiedReason::None: return TEXT("None");
	case EIncrementallyModifiedReason::NotPreviouslyCooked: return TEXT("NotPreviouslyCooked");
	case EIncrementallyModifiedReason::TargetDomainKey:  return TEXT("TargetDomainKey");
	case EIncrementallyModifiedReason::TransitiveBuildDependency:  return TEXT("TransitiveBuildDependency");
	case EIncrementallyModifiedReason::IncrementalCookDisabled:  return TEXT("IncrementalCookDisabled");
	case EIncrementallyModifiedReason::NoGenerator:  return TEXT("NoGenerator");
	case EIncrementallyModifiedReason::GeneratorOtherPlatform: return TEXT("GeneratorOtherPlatform");
	default: return TEXT("Invalid");
	}
}

FIncrementallyModifiedDiagnostics::FIncrementallyModifiedDiagnostics()
{
	const TCHAR* CommandLine = FCommandLine::Get();

	bool bCommandLineOptionSet = false;

	if (FParse::Param(CommandLine, TEXT("WriteCookIncrementallyModifiedDiagnosticsToLogs"))
		|| FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.FinalLog")))
	{
		bWriteFinalLog = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.FinalLog="), bWriteFinalLog);
	if (FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.FinalFiles")))
	{
		bWriteFinalFiles = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.FinalFiles="), bWriteFinalFiles);
	if (FParse::Param(CommandLine, TEXT("Cook.Diagnostic.Modified.Immediate")))
	{
		bWriteImmediateLog = true;
		bCommandLineOptionSet = true;
	}
	bCommandLineOptionSet |= FParse::Bool(CommandLine, TEXT("-Cook.Diagnostic.Modified.Immediate="), bWriteImmediateLog);

	if (!bCommandLineOptionSet)
	{
		bWriteFinalFiles = true;
	}
}

bool FIncrementallyModifiedDiagnostics::IsWriteFinalLog() const
{
	return bWriteFinalLog;
}

bool FIncrementallyModifiedDiagnostics::IsWriteFinalFiles() const
{
	return bWriteFinalFiles;
}

bool FIncrementallyModifiedDiagnostics::IsWriteImmediateLog() const
{
	return bWriteImmediateLog;
}

void FIncrementallyModifiedDiagnostics::AddPackage(FIncrementallyModifiedContext& Context)
{
	check(Context.PackageData);
	check(Context.Artifacts);

	FPackageData& PackageData = PackageDatas.Emplace_GetRef();
	PackageData.AssetClass = Context.AssetClass;
	PackageData.PackageName = Context.PackageData->GetPackageName();
	PackageData.bSelfModified = Context.Artifacts->GetIsPackageModified().Get(false /* DefaultValue */);
	PackageData.Reason = Context.Reason;

	switch (Context.Reason)
	{
	case EIncrementallyModifiedReason::TargetDomainKey:
	{
		TArray<FString>& Lines = PackageData.ReasonLines;
		TArray<FString> ModifiedDependencies;
		Context.Artifacts->TryGetModifiedDependencies(Context.TargetPlatform, Context.GenerationHelper,
			ModifiedDependencies);

		const int32 MaxDependencyCount = 3;
		for (int32 Index = 0; Index < ModifiedDependencies.Num(); ++Index)
		{
			if (Index == MaxDependencyCount)
			{
				Lines.Add(TEXT("..."));
				break;
			}
			Lines.Add(ModifiedDependencies[Index]);
		}
		if (Lines.Num() == 0)
		{
			Lines.Add(TEXT("<UnknownModifiedDependency>"));
		}
		break;
	}
	case EIncrementallyModifiedReason::TransitiveBuildDependency:
		PackageData.ReasonLines.Add(Context.TransitiveBuildDependencyName.ToString());
		break;
	default:
		break;
	}

	if (IsWriteImmediateLog())
	{
		if (PackageData.ReasonLines.Num() == 0)
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}",
				PackageData.PackageName, LexToString(PackageData.Reason));
		}
		else if (PackageData.ReasonLines.Num() == 1)
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}: {ReasonDetail}",
				PackageData.PackageName, LexToString(PackageData.Reason), *PackageData.ReasonLines[0]);
		}
		else
		{
			UE_LOGFMT(LogCook, Display, "Modified: {Package}, {Reason}:",
				PackageData.PackageName, LexToString(PackageData.Reason));
			for (const FString& ReasonLine : PackageData.ReasonLines)
			{
				UE_LOGFMT(LogCook, Display, "    {ReasonDetail}", ReasonLine);
			}
		}

		if (!IsWriteFinalFiles() && !IsWriteFinalLog())
		{
			PackageData.ReasonLines.Empty();
		}
	}
}

void FIncrementallyModifiedDiagnostics::WriteFinal(FStringView OutputDirectory) const
{
	if (IsWriteFinalLog())
	{
		WriteToLog();
	}
	if (IsWriteFinalFiles())
	{
		WriteToFiles(OutputDirectory);
	}
}

void FIncrementallyModifiedDiagnostics::WriteToFiles(FStringView OutputDirectory) const
{
	TMap<FTopLevelAssetPath, TArray<const FPackageData*>> PackagesPerClass;
	SortPackageData(PackagesPerClass);

	{
		TArray<FString> Lines;
		CreateModifiedCookedPackageContent(PackagesPerClass, Lines);

		FString FilePath = FPaths::Combine(OutputDirectory, TEXT("ModifiedCookedPackages.txt"));
		FFileHelper::SaveStringArrayToFile(Lines, *FilePath);
	}

	{
		TArray<FString> Lines;
		CreateModifiedEditorPackageContent(PackagesPerClass, Lines);

		FString FilePath = FPaths::Combine(OutputDirectory, TEXT("ModifiedEditorPackages.txt"));
		FFileHelper::SaveStringArrayToFile(Lines, *FilePath);
	}
}

void FIncrementallyModifiedDiagnostics::WriteToLog() const
{
	TMap<FTopLevelAssetPath, TArray<const FPackageData*>> PackagesPerClass;
	SortPackageData(PackagesPerClass);

	{
		TArray<FString> Lines;
		CreateModifiedCookedPackageContent(PackagesPerClass, Lines);

		UE_LOGF(LogCook, Display, "Start ModifiedCookedPackages.txt");
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogCook, Display, "%ls", *Line);
		}
		UE_LOGF(LogCook, Display, "End ModifiedCookedPackages.txt");
	}

	{
		TArray<FString> Lines;
		CreateModifiedEditorPackageContent(PackagesPerClass, Lines);

		UE_LOGF(LogCook, Display, "Start ModifiedEditorPackages.txt");
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogCook, Display, "%ls", *Line);
		}
		UE_LOGF(LogCook, Display, "End ModifiedEditorPackages.txt");
	}
}

void FIncrementallyModifiedDiagnostics::SortPackageData(TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& OutPackagesPerClass) const
{
	for (const FPackageData& PackageData : PackageDatas)
	{
		OutPackagesPerClass.FindOrAdd(PackageData.AssetClass).Add(&PackageData);
	}

	OutPackagesPerClass.KeySort([](const FTopLevelAssetPath& A, const FTopLevelAssetPath& B)
		{
			return A.Compare(B) < 0;
		});
	for (TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : OutPackagesPerClass)
	{
		Algo::Sort(Pair.Value, [](const FPackageData* A, const FPackageData* B)
			{
				return A->PackageName.LexicalLess(B->PackageName);
			});
	}
}

void FIncrementallyModifiedDiagnostics::CreateModifiedCookedPackageContent(const TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& PackagesPerClass, TArray<FString>& OutLines) const
{
	OutLines.Reserve(PackageDatas.Num() + PackagesPerClass.Num());
	const TCHAR* Indent = TEXT("    ");

	// Reserve leading line for the total
	OutLines.Emplace();
	int32 NumTotalModified = 0;

	for (const TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : PackagesPerClass)
	{
		OutLines.Add(FString::Printf(TEXT("%s, %d"), *Pair.Key.ToString(), Pair.Value.Num()));
		NumTotalModified += Pair.Value.Num();
		for (const FPackageData* PackageData : Pair.Value)
		{
			if (PackageData->ReasonLines.Num() == 0)
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason)));
			}
			else if (PackageData->ReasonLines.Num() == 1)
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s: %s"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason), *PackageData->ReasonLines[0]));
			}
			else
			{
				OutLines.Add(FString::Printf(TEXT("%s%s, %s:"), Indent, *PackageData->PackageName.ToString(),
					LexToString(PackageData->Reason)));
				for (const FString& ReasonLine : PackageData->ReasonLines)
				{
					OutLines.Add(FString::Printf(TEXT("%s%s%s"), Indent, Indent, *ReasonLine));
				}
			}
		}
	}

	OutLines[0] = FString::Printf(TEXT("Total, %d"), NumTotalModified);
}

void FIncrementallyModifiedDiagnostics::CreateModifiedEditorPackageContent(const TMap<FTopLevelAssetPath, TArray<const FPackageData*>>& PackagesPerClass, TArray<FString>& OutLines) const
{
	int32 NumTotalModified = 0;

	OutLines.Reserve(PackageDatas.Num() + PackagesPerClass.Num() + 1);
	const TCHAR* Indent = TEXT("    ");

	// Reserve leading line for the total
	OutLines.Emplace();

	for (const TPair<FTopLevelAssetPath, TArray<const FPackageData*>>& Pair : PackagesPerClass)
	{
		int NumClassModified = 0;
		int32 ClassModifiedIndex = -1;
		for (const FPackageData* PackageData : Pair.Value)
		{
			if (PackageData->bSelfModified)
			{
				if (ClassModifiedIndex == -1)
				{
					ClassModifiedIndex = OutLines.Num();
					OutLines.Emplace();
				}
				OutLines.Add(FString::Printf(TEXT("%s%s"), Indent, *PackageData->PackageName.ToString()));
				++NumClassModified;
			}
		}
		if (ClassModifiedIndex != -1)
		{
			OutLines[ClassModifiedIndex] = FString::Printf(TEXT("%s, %d"), *Pair.Key.ToString(), NumClassModified);
			NumTotalModified += NumClassModified;
		}
	}

	OutLines[0] = FString::Printf(TEXT("Total, %d"), NumTotalModified);
}

} // namespace UE::Cook