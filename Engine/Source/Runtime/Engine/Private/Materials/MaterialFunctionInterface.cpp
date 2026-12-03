// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialFunctionInterface.h"

#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialCookDeterminism.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectEditorOptionalSupport.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialFunctionInterface)

///////////////////////////////////////////////////////////////////////////////
// UMaterialFunctionInterfaceEditorOnlyData
///////////////////////////////////////////////////////////////////////////////
void UMaterialFunctionInterfaceEditorOnlyData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

#if WITH_EDITORONLY_DATA
	if (!IsTemplate())
	{
		// If our owner material function isn't pointing to this EditorOnlyData it means this object's name
		// doesn't match the default created object name and we need to fix our pointer into the material function interface
		UMaterialFunctionInterface* MFInterface = CastChecked<UMaterialFunctionInterface>(GetOuter());
		if (MFInterface->EditorOnlyData != this)
		{
			MFInterface->EditorOnlyData = this;
		}
	}
#endif
}

///////////////////////////////////////////////////////////////////////////////
// UMaterialFunctionInterface
///////////////////////////////////////////////////////////////////////////////
namespace MaterialFunctionInterface
{
	FString GetEditorOnlyDataName(const TCHAR* InMaterialName)
	{
		return FString::Printf(TEXT("%sEditorOnlyData"), InMaterialName);
	}
}

void UMaterialFunctionInterface::PostInitProperties()
{
#if WITH_EDITORONLY_DATA
	// use the non-templated CreateEditorOnlyData because we need to use the virtual to get the class of the EOData
	// additionally, pass in an overridden name because we have existing EOData in the wild that must load correctly
	UObject* EOData = UE::EditorOptional::CreateEditorOptionalObject(this, GetEditorOnlyDataClass(), *MaterialFunctionInterface::GetEditorOnlyDataName(*GetName()));
	EditorOnlyData = CastChecked<UMaterialFunctionInterfaceEditorOnlyData>(EOData);
#endif
	Super::PostInitProperties();

	// Initialize StateId to something unique, in case this is a new function
	if (!IsTemplate())
	{
		StateId = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::InterfaceInit);
	}
}

void UMaterialFunctionInterface::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	static const auto CVarDuplicateVerbatim = IConsoleManager::Get().FindTConsoleVariableDataBool(TEXT("r.MaterialsDuplicateVerbatim"));
	const bool bKeepStateId = StateId.IsValid() && HasAnyFlags(RF_WasLoaded) && CVarDuplicateVerbatim->GetValueOnAnyThread();
	if (!bKeepStateId)
	{
		// Initialize StateId to something unique, in case this is a new function
		StateId = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::InterfaceDuplicate);
	}
}

void UMaterialFunctionInterface::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	if (EditorOnlyData && !GetPackage()->HasAnyPackageFlags(PKG_Cooked))
	{
		// Test for badly named EditorOnlyData objects
		const FString EditorOnlyDataName = MaterialFunctionInterface::GetEditorOnlyDataName(*GetName());
		if (EditorOnlyData->GetName() != EditorOnlyDataName)
		{
			UMaterialFunctionInterfaceEditorOnlyData* CorrectEditorOnlyDataObj = Cast<UMaterialFunctionInterfaceEditorOnlyData>(StaticFindObject(EditorOnlyData->GetClass(), EditorOnlyData->GetOuter(), *EditorOnlyDataName, EFindObjectFlags::ExactClass));
			if (CorrectEditorOnlyDataObj)
			{
				// Copy data to correct EditorOnlyObject
				TArray<uint8> Data;
				FObjectWriter Ar(EditorOnlyData, Data);
				FObjectReader(CorrectEditorOnlyDataObj, Data);

				// Point EditorOnlyData to the right object
				EditorOnlyData = CorrectEditorOnlyDataObj;
			}
		}
	}
#endif

	if (!StateId.IsValid())
	{
		StateId = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::InterfacePostLoad);
	}
}

#if WITH_EDITORONLY_DATA
void UMaterialFunctionInterface::DeclareConstructClasses(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass)
{
	Super::DeclareConstructClasses(OutConstructClasses, SpecificSubclass);
	OutConstructClasses.Add(FTopLevelAssetPath(UMaterialFunctionInterfaceEditorOnlyData::StaticClass()));
}
#endif

void UMaterialFunctionInterface::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITORONLY_DATA
	for (FName TagName : { GET_MEMBER_NAME_CHECKED(UMaterialFunctionInterface, CombinedInputTypes),
		GET_MEMBER_NAME_CHECKED(UMaterialFunctionInterface, CombinedOutputTypes) })
	{
		// Hide the combined input/output types as they are only needed in code
		if (FAssetRegistryTag* AssetTag = Context.FindTag(TagName); AssetTag)
		{
			AssetTag->Type = UObject::FAssetRegistryTag::TT_Hidden;
		}
	}
#endif
}

bool UMaterialFunctionInterface::Rename(const TCHAR* NewName, UObject* NewOuter, ERenameFlags Flags)
{
	bool bRenamed = Super::Rename(NewName, NewOuter, Flags);
#if WITH_EDITORONLY_DATA
	// if we have EditorOnlyData, also rename it if we are changing the material's name
	if (bRenamed && NewName && EditorOnlyData)
	{
		FString EditorOnlyDataName = MaterialFunctionInterface::GetEditorOnlyDataName(NewName);
		bRenamed = EditorOnlyData->Rename(*EditorOnlyDataName, nullptr, Flags);
	}
#endif
	return bRenamed;
}

UMaterialFunctionInterface* UMaterialFunctionInterface::GetBaseFunctionInterface()
{
	return nullptr;
}

const UMaterialFunctionInterface* UMaterialFunctionInterface::GetBaseFunctionInterface() const
{
	return nullptr;
}

#if WITH_EDITORONLY_DATA

TConstArrayView<TObjectPtr<UMaterialExpression>> UMaterialFunctionInterface::GetExpressions() const
{
	const UMaterialFunctionInterface* BaseFunction = GetBaseFunctionInterface();
	if (BaseFunction && BaseFunction != this)
	{
		return BaseFunction->GetExpressions();
	}
	return TConstArrayView<TObjectPtr<UMaterialExpression>>();
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

const FString& UMaterialFunctionInterface::GetDescription() const
{
	return GetDescriptionText().ToString();
}

const FText& UMaterialFunctionInterface::GetDescriptionText() const
{
	const UMaterialFunctionInterface* BaseFunction = GetBaseFunctionInterface();
	return (BaseFunction && BaseFunction != this) ? BaseFunction->GetDescriptionText() : FText::GetEmpty();
}

bool UMaterialFunctionInterface::GetReentrantFlag() const
{
	const UMaterialFunctionInterface* BaseFunction = GetBaseFunctionInterface();
	if (BaseFunction && BaseFunction != this)
	{
		return BaseFunction->GetReentrantFlag();
	}
	return false;
}

void UMaterialFunctionInterface::SetReentrantFlag(bool bIsReentrant)
{
	UMaterialFunctionInterface* BaseFunction = GetBaseFunctionInterface();
	if (BaseFunction && BaseFunction != this)
	{
		BaseFunction->SetReentrantFlag(bIsReentrant);
	}
}

void UMaterialFunctionInterface::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	#if 0 // temporary to unblock people, tracked as UE-109810
	{
		FMaterialUpdateContext UpdateContext;
		ForceRecompileForRendering(UpdateContext, nullptr);
	}
	#endif
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

bool UMaterialFunctionInterface::Modify(bool bAlwaysMarkDirty)
{
	// The expression collection lives on the editor-only data, so it must be recorded for undo along with the function.
	if (EditorOnlyData)
	{
		EditorOnlyData->Modify(bAlwaysMarkDirty);
	}
	return Super::Modify(bAlwaysMarkDirty);
}

void UMaterialFunctionInterface::ForceRecompileForRendering(FMaterialUpdateContext& UpdateContext, UMaterial* InPreviewMaterial)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialFunctionInterface::ForceRecompileForRendering)

	//@todo - recreate guid only when needed, not when a comment changes
	StateId = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::Compile);

	// Go through all materials in memory and recompile them if they use this function
	for (TObjectIterator<UMaterialInterface> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
	{
		UMaterialInterface* CurrentMaterialInterface = *It;
		if (CurrentMaterialInterface == InPreviewMaterial)
		{
			continue;
		}

		bool bRecompile = false;

		// Preview materials often use expressions for rendering that are not in their Expressions array,
		// And therefore their MaterialFunctionInfos are not up to date.
		// However we don't want to trigger this if the Material is a preview material itself. This can now be the case with thumbnail preview materials for material functions.
		if (InPreviewMaterial && !InPreviewMaterial->bIsPreviewMaterial)
		{
			UMaterial* CurrentMaterial = Cast<UMaterial>(CurrentMaterialInterface);
			if (CurrentMaterial && CurrentMaterial->bIsPreviewMaterial)
			{
				bRecompile = true;
			}
		}

		if (!bRecompile)
		{
			UMaterialFunctionInterface* Self = this;
			CurrentMaterialInterface->IterateDependentFunctions(
				[Self, &bRecompile](UMaterialFunctionInterface* InFunction)
				{
					if (InFunction == Self)
					{
						bRecompile = true;
						return false;
					}
					return true;
				});
		}

		if (bRecompile)
		{
			// Propagate the change to this material
			UpdateContext.AddMaterialInterface(CurrentMaterialInterface);
			CurrentMaterialInterface->ForceRecompileForRendering(EMaterialShaderPrecompileMode::None);
		}
	}
}

bool UMaterialFunctionInterface::GetParameterOverrideValue(EMaterialParameterType Type, const FName& ParameterName, FMaterialParameterMetadata& OutValue, FMFRecursionGuard RecursionGuard) const
{
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedScalarParameter(const FHashedMaterialParameterInfo& ParameterInfo, float& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::Scalar, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.AsScalar();
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedVectorParameter(const FHashedMaterialParameterInfo& ParameterInfo, FLinearColor& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::Vector, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.AsLinearColor();
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedTextureParameter(const FHashedMaterialParameterInfo& ParameterInfo, class UTexture*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::Texture, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.Texture;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedTextureCollectionParameter(const FHashedMaterialParameterInfo& ParameterInfo, class UTextureCollection*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::TextureCollection, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.TextureCollection;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedRuntimeVirtualTextureParameter(const FHashedMaterialParameterInfo& ParameterInfo, class URuntimeVirtualTexture*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::RuntimeVirtualTexture, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.RuntimeVirtualTexture;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedSparseVolumeTextureParameter(const FHashedMaterialParameterInfo& ParameterInfo, class USparseVolumeTexture*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::SparseVolumeTexture, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.SparseVolumeTexture;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedToonProfileParameter(const FHashedMaterialParameterInfo& ParameterInfo, class UToonProfile*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::ToonProfile, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.ToonProfile;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedFontParameter(const FHashedMaterialParameterInfo& ParameterInfo, class UFont*& OutFontValue, int32& OutFontPage)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::Font, ParameterInfo.GetName(), Meta))
	{
		OutFontValue = Meta.Value.Font.Value;
		OutFontPage = Meta.Value.Font.Page;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedStaticSwitchParameter(const FHashedMaterialParameterInfo& ParameterInfo, bool& OutValue, FGuid& OutExpressionGuid)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::StaticSwitch, ParameterInfo.GetName(), Meta))
	{
		OutExpressionGuid = Meta.ExpressionGuid;
		OutValue = Meta.Value.AsStaticSwitch();
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedParameterCollectionParameter(const FHashedMaterialParameterInfo& ParameterInfo, class UMaterialParameterCollection*& OutValue)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::ParameterCollection, ParameterInfo.GetName(), Meta))
	{
		OutValue = Meta.Value.ParameterCollection;
		return true;
	}
	return false;
}

bool UMaterialFunctionInterface::OverrideNamedStaticComponentMaskParameter(const FHashedMaterialParameterInfo& ParameterInfo, bool& OutR, bool& OutG, bool& OutB, bool& OutA, FGuid& OutExpressionGuid)
{
	FMaterialParameterMetadata Meta;
	if (GetParameterOverrideValue(EMaterialParameterType::Scalar, ParameterInfo.GetName(), Meta))
	{
		OutExpressionGuid = Meta.ExpressionGuid;
		OutR = Meta.Value.Bool[0];
		OutG = Meta.Value.Bool[1];
		OutB = Meta.Value.Bool[2];
		OutA = Meta.Value.Bool[3];
		return true;
	}
	return false;
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
const UClass* UMaterialFunctionInterface::GetEditorOnlyDataClass() const
{
	return UMaterialFunctionInterfaceEditorOnlyData::StaticClass();
}
#endif // WITH_EDITORONLY_DATA
