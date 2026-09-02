// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/DataValidation.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetDataToken.h"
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
	TOptional<FIoHash> ComputePackageValidationHash(const FName PackageName, const bool bIncludeSoftRefs)
	{
		if (IAssetRegistryInterface* AssetRegistry = IAssetRegistryInterface::GetPtr())
		{
			FAssetPackageData PackageData;
			if (AssetRegistry->TryGetAssetPackageData(PackageName, PackageData) == AssetRegistry::EExists::Exists)
			{
				return ComputePackageValidationHash(PackageName, PackageData, bIncludeSoftRefs);
			}
		}
		return TOptional<FIoHash>();
	}

	FIoHash ComputePackageValidationHash(const FName PackageName, const FAssetPackageData& PackageData, const bool bIncludeSoftRefs)
	{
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

				// Note: This only includes C++ and Verse types, as BP classes will be handled via the dependency code below (without needing to load them)
				if (FPackageName::IsScriptPackage(ClassNameStr.ToView()) || FPackageName::IsVersePackage(ClassNameStr.ToView()))
				{
					// ImportedClasses lists imported script symbols, which can be UClass, UScriptStruct, or UEnum. Load as the common base UStruct
					if (const UStruct* ImportedStruct = LoadObject<UStruct>(nullptr, ClassNameStr.ToView()))
					{
						const FBlake3Hash& SchemaHash = ImportedStruct->GetSchemaHash(/*bSkipEditorOnly*/false);
						Hasher.Update(MakeMemoryView(SchemaHash.GetBytes(), sizeof(FBlake3Hash)));
					}
				}
			}
		}

		// Include the saved hash of each direct package dependency to detect changes in referenced assets
		if (IAssetRegistryInterface* AssetRegistry = IAssetRegistryInterface::GetPtr())
		{
			const AssetRegistry::FDependencyQuery Flags = bIncludeSoftRefs ? AssetRegistry::FDependencyQuery() : AssetRegistry::FDependencyQuery(AssetRegistry::EDependencyQuery::Hard);
			
			TArray<FName> Dependencies;
			AssetRegistry->GetDependencies(PackageName, Dependencies, AssetRegistry::EDependencyCategory::Package, Flags);

			Dependencies.Sort(FNameLexicalLess()); // Sort for determinism
			for (const FName Dependency : Dependencies)
			{
				FNameBuilder DependencyStr(Dependency);

				// Skip C++ and Verse packages, as they were handled via the class imports above
				if (!FPackageName::IsScriptPackage(DependencyStr.ToView()) && !FPackageName::IsVersePackage(DependencyStr.ToView()))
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

	TMap<FName, FIoHash> ComputePackageValidationHashes(TConstArrayView<FName> PackageNames, const bool bIncludeSoftRefs)
	{
		// Note: ComputePackageValidationHash can call LoadObject to resolve imported classes, so this loop runs
		//       sequentially rather than in parallel, as a worker thread can't safely call LoadObject.
		//       Making this parallel would require pre-loading all the imported classes prior to running the hash 
		//       generation. TryGetAssetPackageData only takes a read-lock so is already safe to parallelize.
		TMap<FName, FIoHash> Result;
		Result.Reserve(PackageNames.Num());
		for (const FName PackageName : PackageNames)
		{
			if (TOptional<FIoHash> Hash = ComputePackageValidationHash(PackageName, bIncludeSoftRefs))
			{
				Result.Add(PackageName, *Hash);
			}
		}
		return Result;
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
