// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/DataValidation.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetDataToken.h"
#include "Async/ParallelFor.h"
#include "Hash/Blake3.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataValidation)

namespace UE::DataValidation
{
	const FName MessageLogName("AssetCheck");

#if WITH_EDITOR
	static FIoHash ComputePackageValidationHash(const FName PackageName, const FAssetPackageData& PackageData, const bool bIncludeSoftRefs, IAssetRegistryInterface* AssetRegistry, const TMap<FString, FBlake3Hash>* ResolvedSchemaHashes)
	{
		// IMPORTANT: This may be called from multiple threads (via ComputePackageValidationHashes), so only do things in here that are thread-safe from that implementation (eg, using ResolvedSchemaHashes if provided rather than calling LoadObject)

		FBlake3 Hasher;

		// Include the package saved hash
		{
			const FIoHash SavedHash = PackageData.GetPackageSavedHash();
			Hasher.Update(MakeMemoryView(SavedHash.GetBytes(), sizeof(FIoHash::ByteArray)));
		}

		// Include the schema hash of each imported class to detect property layout changes without a resave
		{
			TArray<FName> ImportedClasses = PackageData.ImportedClasses;
			ImportedClasses.Sort(FNameLexicalLess()); // Sort for determinism

			for (const FName ClassName : ImportedClasses)
			{
				FNameBuilder ClassNameStr(ClassName);
				FStringView ClassNameStrView = ClassNameStr.ToView();

				// Note: This only includes C++ and Verse types, as BP classes will be handled via the dependency code below (without needing to load them)
				if (FPackageName::IsScriptPackage(ClassNameStrView) || FPackageName::IsVersePackage(ClassNameStrView))
				{
					if (ResolvedSchemaHashes)
					{
						if (const FBlake3Hash* SchemaHashPtr = ResolvedSchemaHashes->FindByHash(GetTypeHash(ClassNameStrView), ClassNameStrView);
							SchemaHashPtr && !SchemaHashPtr->IsZero())
						{
							Hasher.Update(MakeMemoryView(SchemaHashPtr->GetBytes(), sizeof(FBlake3Hash)));
						}
					}
					else if (const UStruct* ImportedStruct = LoadObject<UStruct>(nullptr, ClassNameStrView))
					{
						const FBlake3Hash& SchemaHash = ImportedStruct->GetSchemaHash(/*bSkipEditorOnly*/false);
						Hasher.Update(MakeMemoryView(SchemaHash.GetBytes(), sizeof(FBlake3Hash)));
					}
				}
			}
		}

		// Include the saved hash of each direct package dependency to detect changes in referenced assets
		if (AssetRegistry)
		{
			const AssetRegistry::FDependencyQuery Flags = bIncludeSoftRefs ? AssetRegistry::FDependencyQuery() : AssetRegistry::FDependencyQuery(AssetRegistry::EDependencyQuery::Hard);

			TArray<FName> Dependencies;
			AssetRegistry->GetDependencies(PackageName, Dependencies, AssetRegistry::EDependencyCategory::Package, Flags);

			Dependencies.Sort(FNameLexicalLess()); // Sort for determinism
			for (const FName Dependency : Dependencies)
			{
				FNameBuilder DependencyStr(Dependency);
				FStringView DependencyStrView = DependencyStr.ToView();

				// Skip C++ and Verse packages, as they were handled via the class imports above
				if (!FPackageName::IsScriptPackage(DependencyStrView) && !FPackageName::IsVersePackage(DependencyStrView))
				{
					if (FAssetPackageData DependencyPackageData;
						AssetRegistry->TryGetAssetPackageData(Dependency, DependencyPackageData) == AssetRegistry::EExists::Exists)
					{
						const FIoHash DependencySavedHash = DependencyPackageData.GetPackageSavedHash();
						Hasher.Update(MakeMemoryView(DependencySavedHash.GetBytes(), sizeof(FIoHash::ByteArray)));
					}
				}
			}
		}

		return FIoHash(Hasher.Finalize());
	}

	TOptional<FIoHash> ComputePackageValidationHash(const FName PackageName, const bool bIncludeSoftRefs)
	{
		if (IAssetRegistryInterface* AssetRegistry = IAssetRegistryInterface::GetPtr())
		{
			FAssetPackageData PackageData;
			if (AssetRegistry->TryGetAssetPackageData(PackageName, PackageData) == AssetRegistry::EExists::Exists)
			{
				return ComputePackageValidationHash(PackageName, PackageData, bIncludeSoftRefs, AssetRegistry, nullptr);
			}
		}
		return TOptional<FIoHash>();
	}

	FIoHash ComputePackageValidationHash(const FName PackageName, const FAssetPackageData& PackageData, const bool bIncludeSoftRefs)
	{
		return ComputePackageValidationHash(PackageName, PackageData, bIncludeSoftRefs, IAssetRegistryInterface::GetPtr(), nullptr);
	}

	TMap<FName, FIoHash> ComputePackageValidationHashes(TConstArrayView<FName> PackageNames, const bool bIncludeSoftRefs)
	{
		IAssetRegistryInterface* AssetRegistry = IAssetRegistryInterface::GetPtr();
		if (!AssetRegistry)
		{
			return {};
		}

		// Pre-resolve the package data and class import schema's before starting the hashing loop below
		// Similar assets typically have similar imports, so resolving the class data first can have
		// a significant performance improvement, even when running single-threaded
		TArray<TOptional<FAssetPackageData>> PackageDatas;
		PackageDatas.Reserve(PackageNames.Num());
		TMap<FString, FBlake3Hash> ResolvedSchemaHashes;
		for (const FName PackageName : PackageNames)
		{
			FAssetPackageData PackageData;
			if (AssetRegistry->TryGetAssetPackageData(PackageName, PackageData) == AssetRegistry::EExists::Exists)
			{
				// Preload any imported classes
				for (const FName ClassName : PackageData.ImportedClasses)
				{
					FNameBuilder ClassNameStr(ClassName);
					FStringView ClassNameStrView = ClassNameStr.ToView();

					// Note: This only includes C++ and Verse types (to match ComputePackageValidationHash)
					if (FPackageName::IsScriptPackage(ClassNameStrView) || FPackageName::IsVersePackage(ClassNameStrView))
					{
						if (!ResolvedSchemaHashes.ContainsByHash(GetTypeHash(ClassNameStrView), ClassNameStrView))
						{
							if (const UStruct* ImportedStruct = LoadObject<UStruct>(nullptr, ClassNameStrView))
							{
								const FBlake3Hash& SchemaHash = ImportedStruct->GetSchemaHash(/*bSkipEditorOnly*/false);
								ResolvedSchemaHashes.Add(FString(ClassNameStrView), SchemaHash);
							}
							else
							{
								// Add a zero hash (default constructed) so that we don't try and resolve this struct again
								ResolvedSchemaHashes.Add(FString(ClassNameStrView));
							}
						}
					}
				}

				PackageDatas.Emplace(MoveTemp(PackageData));
			}
			else
			{
				PackageDatas.Emplace(); // Unset TOptional
			}
		}

		check(PackageNames.Num() == PackageDatas.Num());

		// The actual hash is fast, so we have to be doing a considerable amount of work before running it in parallel yields an improvement
		static constexpr int32 ParallelBatchSize = 2000;
		if (PackageNames.Num() <= ParallelBatchSize)
		{
			TMap<FName, FIoHash> Result;
			Result.Reserve(PackageNames.Num());
			for (int32 Index = 0; Index < PackageNames.Num(); ++Index)
			{
				if (PackageDatas[Index])
				{
					Result.Add(PackageNames[Index], ComputePackageValidationHash(PackageNames[Index], *PackageDatas[Index], bIncludeSoftRefs, AssetRegistry, &ResolvedSchemaHashes));
				}
			}
			return Result;
		}
		else
		{
			// Compute the hashes in parallel
			TArray<TOptional<FIoHash>> PackageHashes;
			PackageHashes.SetNum(PackageNames.Num());
			ParallelFor(TEXT("ComputePackageValidationHashes"), PackageNames.Num(), ParallelBatchSize,
				[&PackageNames, &PackageDatas, &PackageHashes, &ResolvedSchemaHashes, bIncludeSoftRefs, AssetRegistry](int32 Index)
				{
					if (PackageDatas[Index])
					{
						PackageHashes[Index] = ComputePackageValidationHash(PackageNames[Index], *PackageDatas[Index], bIncludeSoftRefs, AssetRegistry, &ResolvedSchemaHashes);
					}
				});

			check(PackageNames.Num() == PackageHashes.Num());

			// Zip the hash results back into the result map
			TMap<FName, FIoHash> Result;
			Result.Reserve(PackageNames.Num());
			for (int32 Index = 0; Index < PackageNames.Num(); ++Index)
			{
				if (PackageHashes[Index])
				{
					Result.Add(PackageNames[Index], *PackageHashes[Index]);
				}
			}
			return Result;
		}
	}
#endif	// WITH_EDITOR
} // namespace UE::DataValidation

EDataValidationResult CombineDataValidationResults(EDataValidationResult Result1, EDataValidationResult Result2)
{
	/**
	 * Anything combined with an Invalid result is Invalid. Any result combined with a NotValidated result is the same result
	 *
	 * The combined results should match the following matrix
	 *
	 *				|	NotValidated	|	Valid	|	Invalid
	 * -------------+-------------------+-----------+----------
	 * NotValidated	|	NotValidated	|	Valid	|	Invalid
	 * Valid		|	Valid			|	Valid	|	Invalid
	 * Invalid		|	Invalid			|	Invalid	|	Invalid
	 *
	 */

	if (Result1 == EDataValidationResult::Invalid || Result2 == EDataValidationResult::Invalid)
	{
		return EDataValidationResult::Invalid;
	}

	if (Result1 == EDataValidationResult::Valid || Result2 == EDataValidationResult::Valid)
	{
		return EDataValidationResult::Valid;
	}

	return EDataValidationResult::NotValidated;
}
	
FDataValidationContext::FIssue::FIssue(TSharedRef<FTokenizedMessage> InTokenizedMessage)
	: Message()
	, Severity(InTokenizedMessage->GetSeverity())
	, TokenizedMessage(InTokenizedMessage)
{}

void FDataValidationContext::AddWarning(const FText& Text)
{
	Issues.Emplace(Text, EMessageSeverity::Warning);
	NumWarnings++;
}

void FDataValidationContext::AddError(const FText& Text)
{
	Issues.Emplace(Text, EMessageSeverity::Error);
	NumErrors++;
}

void FDataValidationContext::AddMessage(TSharedRef<FTokenizedMessage> InMessage)
{
	switch(InMessage->GetSeverity())
	{
	case EMessageSeverity::Error:
		++NumErrors;
		break;
	case EMessageSeverity::Warning:
	case EMessageSeverity::PerformanceWarning:
		++NumWarnings;
		break;
	case EMessageSeverity::Info:
	default:
		break;
	}	
	Issues.Emplace(InMessage);
}

TSharedRef<FTokenizedMessage> FDataValidationContext::AddMessage(const FAssetData& ForAsset, EMessageSeverity::Type InSeverity, FText InText)
{
	TSharedRef<FTokenizedMessage> Message = FTokenizedMessage::Create(InSeverity);
	if (ForAsset.IsValid())
	{
		Message->AddToken(FAssetDataToken::Create(ForAsset));
	}
	if (!InText.IsEmpty())
	{
		Message->AddText(InText);
	}
	AddMessage(Message);
	return Message;
}

TSharedRef<FTokenizedMessage> FDataValidationContext::AddMessage(EMessageSeverity::Type InSeverity, FText InText)
{
	TSharedRef<FTokenizedMessage> Message = FTokenizedMessage::Create(InSeverity, InText);
	AddMessage(Message);
	return Message;
}

void FDataValidationContext::SplitIssues(TArray<FText>& Warnings, TArray<FText>& Errors, TArray<TSharedRef<FTokenizedMessage>>* Messages) const
{
	for (const FIssue& Issue : GetIssues())
	{
		if (Issue.Severity == EMessageSeverity::Error || Issue.Severity == EMessageSeverity::Warning)
		{
			FText Message = Issue.Message;
			if (Issue.TokenizedMessage)
			{
				Message = Issue.TokenizedMessage->ToText();
			}

			if (Issue.Severity == EMessageSeverity::Error)
			{
				Errors.Add(MoveTemp(Message));
			}
			else if (Issue.Severity == EMessageSeverity::Warning)
			{
				Warnings.Add(MoveTemp(Message));
			}
		}

		if (Messages)
		{
			if (Issue.TokenizedMessage)
			{
				Messages->Add(Issue.TokenizedMessage.ToSharedRef());
			}
			else
			{
				Messages->Add(FTokenizedMessage::Create(Issue.Severity, Issue.Message));
			}
		}
	}
}
