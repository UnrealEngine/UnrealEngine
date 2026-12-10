// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphModule.h"

#include "AssetBlueprintGraphActions.h"
#include "EdGraphSchema_K2.h"
#include "BlueprintTypePromotion.h"
#include "Modules/ModuleManager.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetReinstanceUtilities.h"
#include "KismetCompiler.h"
#include "KismetCompilerMisc.h"
#include "Stats/Stats.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectIterator.h"
#include "UserDefinedStructureCompilerUtils.h"

#define LOCTEXT_NAMESPACE "KismetCompiler"

IMPLEMENT_MODULE( FBlueprintGraphModule, BlueprintGraph );

void FBlueprintGraphModule::ShutdownModule()
{
	UEdGraphSchema_K2::Shutdown();
	FTypePromotion::Shutdown();
	AssetBlueprintGraphActions.Reset();
}

void FBlueprintGraphModule::RegisterGraphAction(const UClass* AssetType, TUniquePtr<FAssetBlueprintGraphActions> Action)
{	
	ensure(!AssetBlueprintGraphActions.Contains(AssetType));
	AssetBlueprintGraphActions.Add(AssetType, MoveTemp(Action));
}

void FBlueprintGraphModule::UnregisterGraphAction(const UClass* AssetType)
{
	AssetBlueprintGraphActions.Remove(AssetType);
}

const FAssetBlueprintGraphActions* FBlueprintGraphModule::GetAssetBlueprintGraphActions(const UClass* AssetType) const
{
	if (const TUniquePtr<FAssetBlueprintGraphActions>* Actions = AssetBlueprintGraphActions.Find(AssetType))
	{
		return Actions->Get();
	}
	return nullptr;
}

//////////////////////////////////////////////////////////////////////////
// IKismetCompilerInterface implementation (formerly FKismet2CompilerModule in the KismetCompiler module)

// Compiles a blueprint.

void FBlueprintGraphModule::CompileStructure(UUserDefinedStruct* Struct, FCompilerResultsLog& Results)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FBlueprintGraphModule::CompileStructure);
	Results.SetSourcePath(Struct->GetPathName());
	FUserDefinedStructureCompilerUtils::CompileStruct(Struct, Results, true);
}

void FBlueprintGraphModule::RefreshVariables(UBlueprint* Blueprint)
{
#if 0 // disabled because this is a costly ensure:
	//  ensure that nothing is using this class cause that would be super bad:
	TArray<UObject*> Instances;
	GetObjectsOfClass(*(Blueprint->GeneratedClass), Instances);
	ensure(Instances.Num() == 0 || Instances.Num() == 1);
#endif

	const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
	FCompilerResultsLog MessageLog;

	bool bMissingProperty = false;
	TArray<int32> MissingVariables;

	for (int32 VarIndex = 0; VarIndex < Blueprint->NewVariables.Num(); ++VarIndex)
	{
		FProperty* ExistingVariable = Blueprint->GeneratedClass->FindPropertyByName(Blueprint->NewVariables[VarIndex].VarName);
		if( ExistingVariable == nullptr || ExistingVariable->GetOwner<UObject>() != Blueprint->GeneratedClass)
		{
			MissingVariables.Add(VarIndex);
		}
	}

	if(MissingVariables.Num() != 0)
	{
		UObject* OldCDO = Blueprint->GeneratedClass->GetDefaultObject(false);
		auto Reinstancer = FBlueprintCompileReinstancer::Create(*Blueprint->GeneratedClass);
		ensure(!OldCDO || OldCDO->GetClass() != *Blueprint->GeneratedClass);
		// move old cdo aside:
		if(OldCDO)
		{
			OldCDO->Rename(NULL, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_AllowPackageLinkerMismatch);
		}
		Blueprint->GeneratedClass->SetDefaultObject(nullptr);

		// add missing properties:
		for( int32 MissingVarIndex : MissingVariables)
		{
			FProperty* NewProperty = FKismetCompilerUtilities::CreatePropertyOnScope(
				Blueprint->GeneratedClass,
				Blueprint->NewVariables[MissingVarIndex].VarName,
				Blueprint->NewVariables[MissingVarIndex].VarType,
				Blueprint->GeneratedClass,
				CPF_None,
				K2Schema,
				MessageLog);

			if(NewProperty)
			{
				NewProperty->PropertyLinkNext = Blueprint->GeneratedClass->PropertyLink;
				Blueprint->GeneratedClass->PropertyLink = NewProperty;
			}
		}

		Blueprint->GeneratedClass->Bind();
		Blueprint->GeneratedClass->StaticLink(true);
		// regenerate CDO:
		Blueprint->GeneratedClass->GetDefaultObject();

		// cpfuo:
		UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
		Params.bNotifyObjectReplacement = true;
		UEngine::CopyPropertiesForUnrelatedObjects(OldCDO, Blueprint->GeneratedClass->GetDefaultObject(false), Params);
	}
}

// Recover a corrupted blueprint
void FBlueprintGraphModule::RecoverCorruptedBlueprint(class UBlueprint* Blueprint)
{
	UPackage* Package = Blueprint->GetOutermost();

	// Get rid of any stale classes
	for (FThreadSafeObjectIterator ObjIt; ObjIt; ++ObjIt)
	{
		UObject* TestObject = *ObjIt;
		if (TestObject->GetOuter() == Package)
		{
			// This object is in the blueprint package; is it expected?
			if (UClass* TestClass = Cast<UClass>(TestObject))
			{
				if ((TestClass != Blueprint->SkeletonGeneratedClass) && (TestClass != Blueprint->GeneratedClass))
				{
					// Unexpected UClass
					FKismetCompilerUtilities::ConsignToOblivion(TestClass, false);
				}
			}
		}
	}

	CollectGarbage( GARBAGE_COLLECTION_KEEPFLAGS );
}

void FBlueprintGraphModule::RemoveBlueprintGeneratedClasses(class UBlueprint* Blueprint)
{
	if (Blueprint != NULL)
	{
		// Order unfortunately matters, as we want to allow UBlueprintGeneratedClass::GetAuthoritativeClass to function
		// correctly for as long as possible:
		if (Blueprint->SkeletonGeneratedClass != NULL)
		{
			FKismetCompilerUtilities::ConsignToOblivion(Blueprint->SkeletonGeneratedClass, Blueprint->bIsRegeneratingOnLoad);
			Blueprint->SkeletonGeneratedClass = NULL;
		}

		if (Blueprint->GeneratedClass != NULL)
		{
			FKismetCompilerUtilities::ConsignToOblivion(Blueprint->GeneratedClass, Blueprint->bIsRegeneratingOnLoad);
			Blueprint->GeneratedClass = NULL;
		}
	}
}

void FBlueprintGraphModule::OverrideBPTypeForClass(UClass* Class, TSubclassOf<UBlueprint> BlueprintType)
{
	check(Class && BlueprintType);
	#if DO_CHECK
	if (const TSubclassOf<UBlueprint>* ExistingBlueprintType = ClassToBPType.Find(Class->GetClassPathName()))
	{
		ensureMsgf(false,
			TEXT("Ambiguous mapping attempting to add %s to %s when mapping to %s exists"),
			*(Class->GetFullName()), *(BlueprintType.Get()->GetFullName()),
			*(ExistingBlueprintType->Get()->GetFullName())
		);
	}
	#endif // DO_CHECK

	ClassToBPType.Add(Class->GetClassPathName(), BlueprintType);
}

void FBlueprintGraphModule::OverrideBPTypeForClassInEditor(UClass* Class, TSubclassOf<UBlueprint> BlueprintType)
{
	check(Class && BlueprintType);
#if DO_CHECK
	if (const TSubclassOf<UBlueprint>* ExistingBlueprintType = ClassToEditorBPType.Find(Class->GetClassPathName()))
	{
		ensureMsgf(false,
			TEXT("Ambiguous mapping attempting to add %s to %s when mapping to %s exists"),
			*(Class->GetFullName()), *(BlueprintType.Get()->GetFullName()),
			*(ExistingBlueprintType->Get()->GetFullName())
		);
	}
#endif // DO_CHECK

	ClassToEditorBPType.Add(Class->GetClassPathName(), BlueprintType);
}

void FBlueprintGraphModule::OverrideBPGCTypeForBPType(TSubclassOf<UBlueprint> BlueprintType, TSubclassOf<UBlueprintGeneratedClass> BPGCType)
{
	check(BlueprintType && BPGCType);
#if DO_CHECK
	if (const TSubclassOf<UBlueprintGeneratedClass>* ExistingBlueprintType = BPTypeToBPGCType.Find(BlueprintType))
	{
		ensureMsgf(false,
			TEXT("Ambiguous mapping attempting to add %s to %s when mapping to %s exists"),
			*(BlueprintType.Get()->GetFullName()), *(BPGCType.Get()->GetFullName()),
			*(ExistingBlueprintType->Get()->GetFullName())
		);
	}
#endif // DO_CHECK

	BPTypeToBPGCType.Add(BlueprintType, BPGCType);
}

void FBlueprintGraphModule::ValidateBPAndClassType(UBlueprint* BP, FCompilerResultsLog& OutResults)
{
	// validation can become a warning as this matures, for now just note:

	if (BP->BlueprintType == BPTYPE_MacroLibrary)
	{
		// macros will contain macros of all sorts of UClasses, they only have a notional
		// type for scoping purposes, it is not useful to inspect their GeneratedClass:
		return;
	}

	UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(BP->GeneratedClass);
	if(!BPGC)
	{
		return;
	}

	// validate according to ClassToBPType:
	{
		TSubclassOf<UBlueprint> ExpectedType = FindBlueprintType(BPGC, ClassToBPType);
		if(!BP->GetClass()->IsChildOf(ExpectedType))
		{
			OutResults.Note(
				*(FText::Format(
					LOCTEXT("BPGCTypeMismatch_Blueprint", "@@ has an incorrect BP type - this type of blueprint ({0}) needs to be converted."),
					FText::FromString(BP->GetFullName())).ToString()),
				BP
			);
		}
	}

	// validate according to ClassToEditorBPType:
	if (::IsEditorOnlyObject(BP->GetOutermost()))
	{
		TSubclassOf<UBlueprint> ExpectedType = FindBlueprintType(BPGC, ClassToEditorBPType);
		if (!BP->GetClass()->IsChildOf(ExpectedType))
		{
			OutResults.Note(
				*(FText::Format(
					LOCTEXT("BPGCTypeMismatch_EditorOnlyBlueprint", "@@ has an incorrect editor BP type - this type of blueprint ({0}) needs to be converted."),
					FText::FromString(BP->GetFullName())).ToString()),
				BP
			);
		}
	}

	// validate according to BPTypeToBPGCType:
	for (TPair<TSubclassOf<UBlueprint>, TSubclassOf<UBlueprintGeneratedClass>> BPTypeToBPGCTypeIter : BPTypeToBPGCType)
	{
		// if there's a BP type implied by the BPGC we want it to match the provided BP:
		if(BP->GetClass()->IsChildOf(BPTypeToBPGCTypeIter.Key))
		{
			if (!BPGC->GetClass()->IsChildOf(BPTypeToBPGCTypeIter.Value))
			{
				OutResults.Note(
					*(FText::Format(
						LOCTEXT("BPGCTypeMismatch_GeneratedClass", "@@ has an incorrect BPGC type - this type of blueprint ({0}) needs to sanitize its class."),
						FText::FromString(BP->GetFullName())).ToString()),
					BP
				);
			}
		}

		// if there's a class implied by the BP type we want it to match the provided BPGC:
		if(BPGC->GetClass()->IsChildOf(BPTypeToBPGCTypeIter.Value))
		{
			if (!BP->GetClass()->IsChildOf(BPTypeToBPGCTypeIter.Key))
			{
				OutResults.Note(
					*(FText::Format(
						LOCTEXT("BPGCTypeMismatch_ClassGeneratedBy", "@@ has an incorrect BP type - this blueprint ({0}) needs to be converted to a different type of blueprint."),
						FText::FromString(BP->GetFullName())).ToString()),
					BP
				);
			}
		}
	}
}

void FBlueprintGraphModule::GetBlueprintTypesForClass(UClass* ParentClass, UClass*& OutBlueprintClass, UClass*& OutBlueprintGeneratedClass) const
{
	const TMap<TSubclassOf<UBlueprint>, TSubclassOf<UBlueprintGeneratedClass>>& BPTypeToBPGCTypeForLookup = BPTypeToBPGCType;
	const auto GetBPGCTypeForBPType = [&BPTypeToBPGCTypeForLookup](TSubclassOf<UBlueprint> BPType) -> TSubclassOf<UBlueprintGeneratedClass>
	{
		if(const TSubclassOf<UBlueprintGeneratedClass>* BPGCType = BPTypeToBPGCTypeForLookup.Find(BPType))
		{
			return *BPGCType;
		}
		return UBlueprintGeneratedClass::StaticClass();
	};

	// honor ClassToEditorBPType
	if(::IsEditorOnlyObject(ParentClass))
	{
		TSubclassOf<UBlueprint> BlueprintType = FindBlueprintType(ParentClass, ClassToEditorBPType);
		if(BlueprintType != UBlueprint::StaticClass())
		{
			OutBlueprintGeneratedClass = GetBPGCTypeForBPType(BlueprintType);
			OutBlueprintClass = BlueprintType;
			return;
		}
	}

	// no editor mapping found, fall back to ClassToBPType:
	TSubclassOf<UBlueprint> BlueprintType = FindBlueprintType(ParentClass, ClassToBPType);
	if (BlueprintType != UBlueprint::StaticClass())
	{
		OutBlueprintGeneratedClass = GetBPGCTypeForBPType(BlueprintType);
		OutBlueprintClass = BlueprintType;
		return;
	}

	// legacy support for IBlueprintCompiler:
	for ( IBlueprintCompiler* Compiler : Compilers )
	{
		if ( Compiler->GetBlueprintTypesForClass(ParentClass, OutBlueprintClass, OutBlueprintGeneratedClass) )
		{
			return;
		}
	}

	OutBlueprintClass = UBlueprint::StaticClass();
	OutBlueprintGeneratedClass = UBlueprintGeneratedClass::StaticClass();
}

void FBlueprintGraphModule::GetSubclassesWithDifferingBlueprintTypes(UClass* Class, TSet<const UClass*>& OutMismatchedSubclasses) const
{
	UClass* BPClass;
	UClass* BPGeneratedClass;
	GetBlueprintTypesForClass(Class, BPClass, BPGeneratedClass);

	auto CheckClassToBPTypeMap = [](const TMap<FTopLevelAssetPath, TSubclassOf<UBlueprint>>& Map, const UClass* Class, const UClass* BPClass, TSet<const UClass*>& Result)
	{
		for (const TTuple<FTopLevelAssetPath, TSubclassOf<UBlueprint>>& Pair : Map)
		{
			if (const UClass* SupportedClass = FindObject<UClass>(Pair.Key);
				Pair.Value != BPClass && SupportedClass && SupportedClass->IsChildOf(Class))
			{
				Result.Add(SupportedClass);
			}
		}
	};
	CheckClassToBPTypeMap(ClassToBPType, Class, BPClass, OutMismatchedSubclasses);
	CheckClassToBPTypeMap(ClassToEditorBPType, Class, BPClass, OutMismatchedSubclasses);
}

TSubclassOf<UBlueprint> FBlueprintGraphModule::FindBlueprintType(UClass* ForClass, const TMap<FTopLevelAssetPath, TSubclassOf<UBlueprint>>& FromMap)
{
	UClass* Iter = ForClass;
	while (Iter)
	{
		if (const TSubclassOf<UBlueprint>* BPType = FromMap.Find(Iter->GetClassPathName()))
		{
			return *BPType;
		}
		Iter = Iter->GetSuperClass();
	}
	return UBlueprint::StaticClass();
}

#undef LOCTEXT_NAMESPACE
