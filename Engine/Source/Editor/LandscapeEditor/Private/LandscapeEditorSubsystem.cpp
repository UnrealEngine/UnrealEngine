// Copyright Epic Games, Inc. All Rights Reserved.

#include "LandscapeEditorSubsystem.h"

#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Landscape.h"
#include "LandscapeEdMode.h"
#include "LandscapeEditLayer.h"
#include "LandscapeEditorPrivate.h"
#include "LandscapeEditTypes.h"
#include "LandscapeInfo.h"
#include "LandscapeSettings.h"
#include "LandscapeSubsystem.h"
#include "Logging/LogMacros.h"
#include "ScopedTransaction.h"
#include "UObject/Stack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LandscapeEditorSubsystem)

#define LOCTEXT_NAMESPACE "LandscapeEditorSubsystem"

namespace UE::Landscape::EditorSubsystem::Private
{
	/** Raises a script error. Python prefixes the class name. The caller must return straight after. */
	void RaiseError(const FString& Message)
	{
		// RaiseScriptError does nothing without a script frame, so a C++ caller would otherwise get no signal at all.
		if (FFrame::GetThreadLocalTopStackFrame() == nullptr)
		{
			UE_LOGF(LogLandscapeTools, Error, "LandscapeEditorSubsystem: %ls", *Message);
			return;
		}
		UKismetSystemLibrary::RaiseScriptError(Message);
	}

	/** Raises and returns true unless the landscape is valid, lives in the editor world and has edit layers. */
	bool RaiseErrorIfLandscapeIsInvalid(const ALandscape* Landscape)
	{
		if (!IsValid(Landscape))
		{
			RaiseError(TEXT("landscape is None or has been destroyed."));
			return true;
		}

		const UWorld* World = Landscape->GetWorld();
		if (World == nullptr || World->WorldType != EWorldType::Editor)
		{
			RaiseError(FString::Printf(TEXT("landscape '%s' is not in the editor world. PIE and preview worlds are not supported."),
				*Landscape->GetActorNameOrLabel()));
			return true;
		}

		// A landscape actor spawned directly has no edit layers until it is imported, and ALandscape's selection getter checks for one.
		if (Landscape->GetEditLayersConst().IsEmpty())
		{
			RaiseError(FString::Printf(TEXT("landscape '%s' has no edit layers. It has not been initialized with landscape data."),
				*Landscape->GetActorNameOrLabel()));
			return true;
		}

		return false;
	}

	/** Returns the stack index of the named edit layer, or raises and returns INDEX_NONE. */
	int32 FindEditLayerIndexOrRaise(const ALandscape* Landscape, FName EditLayerName)
	{
		if (RaiseErrorIfLandscapeIsInvalid(Landscape))
		{
			return INDEX_NONE;
		}

		const int32 EditLayerIndex = Landscape->GetLayerIndex(EditLayerName);
		if (EditLayerIndex == INDEX_NONE)
		{
			RaiseError(FString::Printf(TEXT("landscape '%s' has no edit layer named '%s'. Call GetEditLayerNames() to list them."),
				*Landscape->GetActorNameOrLabel(), *EditLayerName.ToString()));
		}
		return EditLayerIndex;
	}

	ULandscapeSubsystem* FindLandscapeSubsystemOrRaise()
	{
		const UWorld * World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			RaiseError(TEXT("there is no editor world."));
			return nullptr;
		}

		ULandscapeSubsystem* LandscapeSubsystem = World->GetSubsystem<ULandscapeSubsystem>();
		if (LandscapeSubsystem == nullptr)
		{
			RaiseError(TEXT("there is no landscape subsystem."));
			return nullptr;
		}

		return LandscapeSubsystem;
	}

	/** Raises and returns true if the edit layer is locked, matching the editor UI, which refuses the same operations on locked edit layers. */
	bool RaiseErrorIfEditLayerIsLocked(const ULandscapeEditLayerBase* EditLayer)
	{
		if (EditLayer->IsLocked())
		{
			RaiseError(FString::Printf(TEXT("edit layer '%s' is locked. Call SetEditLayerLocked(..., False) first."),
				*EditLayer->GetName().ToString()));
			return true;
		}
		return false;
	}

	/** Guid of the edit layer Landscape mode targets, used to keep the same edit layer active across operations that shift indices. */
	FGuid GetActiveEditLayerGuid(const ALandscape* Landscape)
	{
		return Landscape->GetEditLayerConst(Landscape->GetSelectedEditLayerIndex())->GetGuid();
	}

	/**
	 * Makes the edit layer at EditLayerIndex the active one. If Landscape mode is editing this landscape, selects it through the mode
	 * and rebuilds the mode's target list, the same two calls the Edit Layers panel makes. Otherwise sets the landscape's selected
	 * edit layer index and requests an editing update of the layers content.
	 */
	void SelectEditLayer(ALandscape* Landscape, int32 EditLayerIndex)
	{
		FEdModeLandscape* LandscapeEdMode = static_cast<FEdModeLandscape*>(GLevelEditorModeTools().GetActiveMode(FBuiltinEditorModes::EM_Landscape));
		if (LandscapeEdMode && LandscapeEdMode->GetLandscape() == Landscape)
		{
			LandscapeEdMode->SetSelectedEditLayer(EditLayerIndex);
			// Each target list entry stores the selected edit layer index it was built with.
			LandscapeEdMode->UpdateTargetList();
		}
		else
		{
			Landscape->SetSelectedEditLayerIndex(EditLayerIndex);
			Landscape->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_Client_Editing);
		}
	}

	void SelectEditLayerOrFallbackToDefault(ALandscape* Landscape, const FGuid& ActiveEditLayerGuid)
	{
		const int32 EditLayerIndex = Landscape->GetLayerIndex(ActiveEditLayerGuid);
		SelectEditLayer(Landscape, EditLayerIndex != INDEX_NONE ? EditLayerIndex : 0);
	}

	/** Returns the named edit layer, or raises and returns null. */
	const ULandscapeEditLayerBase* FindEditLayerOrRaise(const ALandscape* Landscape, FName EditLayerName)
	{
		const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
		return EditLayerIndex != INDEX_NONE ? Landscape->GetEditLayerConst(EditLayerIndex) : nullptr;
	}

	/** Raises and returns true if the edit layer's type has no alpha for the target, e.g. splines edit layers. */
	bool RaiseErrorIfAlphaIsUnsupported(const ULandscapeEditLayerBase* EditLayer, ELandscapeToolTargetType TargetType)
	{
		if (!EditLayer->SupportsAlphaForTargetType(TargetType))
		{
			RaiseError(FString::Printf(TEXT("edit layer '%s' of type %s does not support %s alpha."),
				*EditLayer->GetName().ToString(), *EditLayer->GetClass()->GetName(), *UEnum::GetDisplayValueAsText(TargetType).ToString()));
			return true;
		}
		return false;
	}

	bool SupportsEditLayerAlpha(const ALandscape* Landscape, FName EditLayerName, ELandscapeToolTargetType TargetType)
	{
		const ULandscapeEditLayerBase* EditLayer = FindEditLayerOrRaise(Landscape, EditLayerName);
		return EditLayer && EditLayer->SupportsAlphaForTargetType(TargetType);
	}

	float GetEditLayerAlpha(const ALandscape* Landscape, FName EditLayerName, ELandscapeToolTargetType TargetType)
	{
		const ULandscapeEditLayerBase* EditLayer = FindEditLayerOrRaise(Landscape, EditLayerName);
		if (EditLayer == nullptr || RaiseErrorIfAlphaIsUnsupported(EditLayer, TargetType))
		{
			return 0.0f;
		}
		return EditLayer->GetAlphaForTargetType(TargetType);
	}

	void SetEditLayerAlpha(ALandscape* Landscape, FName EditLayerName, ELandscapeToolTargetType TargetType, float Alpha, const FText& TransactionText)
	{
		const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
		if (EditLayerIndex == INDEX_NONE)
		{
			return;
		}

		ULandscapeEditLayerBase* EditLayer = Landscape->GetEditLayer(EditLayerIndex);
		if (RaiseErrorIfAlphaIsUnsupported(EditLayer, TargetType))
		{
			return;
		}

		if (RaiseErrorIfEditLayerIsLocked(EditLayer))
		{
			return;
		}

		// SetAlphaForTargetType clamps silently, so out-of-range values are rejected here instead.
		const FFloatInterval AlphaRange = EditLayer->GetAlphaRangeForTargetType(TargetType);
		if (!AlphaRange.Contains(Alpha))
		{
			RaiseError(FString::Printf(TEXT("alpha %g is outside the valid range [%g, %g]."), Alpha, AlphaRange.Min, AlphaRange.Max));
			return;
		}

		const FScopedTransaction Transaction(TransactionText);
		EditLayer->SetAlphaForTargetType(TargetType, Alpha, /*bInModify = */true, EPropertyChangeType::ValueSet);
	}
}

TArray<ALandscape*> ULandscapeEditorSubsystem::GetLandscapes() const
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	TArray<ALandscape*> Landscapes;

	const ULandscapeSubsystem* LandscapeSubsystem = FindLandscapeSubsystemOrRaise();
	if (LandscapeSubsystem == nullptr)
	{
		return Landscapes;
	}

	LandscapeSubsystem->ForEachLandscapeInfo([&Landscapes](ULandscapeInfo* LandscapeInfo)
	{
		if (ALandscape* Landscape = LandscapeInfo->LandscapeActor.Get())
		{
			Landscapes.Add(Landscape);
		}
		return true;
	});
	return Landscapes;
}

FName ULandscapeEditorSubsystem::CreateEditLayer(
	ALandscape* Landscape,
	FName EditLayerName,
	TSubclassOf<ULandscapeEditLayerBase> EditLayerType,
	int32 EditLayerStackIndex)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	if (RaiseErrorIfLandscapeIsInvalid(Landscape))
	{
		return NAME_None;
	}

	const TSubclassOf<ULandscapeEditLayerBase> EditLayerClass = EditLayerType
		? EditLayerType
		: TSubclassOf<ULandscapeEditLayerBase>(ULandscapeEditLayer::StaticClass());
	if (EditLayerClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		RaiseError(FString::Printf(TEXT("edit layer type %s is abstract or deprecated. Use a concrete type such as LandscapeEditLayer."),
			*EditLayerClass->GetName()));
		return NAME_None;
	}

	// ALandscape::CreateLayer doesn't enforce single-instance edit layer types; only the editor UI does.
	if (!EditLayerClass.GetDefaultObject()->SupportsMultiple() && !Landscape->GetLayersOfTypeConst(EditLayerClass).IsEmpty())
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' already has an edit layer of type %s, and only one is allowed."),
			*Landscape->GetActorNameOrLabel(), *EditLayerClass->GetName()));
		return NAME_None;
	}

	if (Landscape->IsMaxLayersReached())
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' already has the maximum number of edit layers (%d, set in Landscape project settings)."),
			*Landscape->GetActorNameOrLabel(), GetDefault<ULandscapeSettings>()->MaxNumberOfLayers));
		return NAME_None;
	}

	if (!EditLayerName.IsNone() && !Landscape->IsLayerNameUnique(EditLayerName))
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' already has an edit layer named '%s'."),
			*Landscape->GetActorNameOrLabel(), *EditLayerName.ToString()));
		return NAME_None;
	}

	const int32 NumEditLayers = Landscape->GetEditLayersConst().Num();
	if (EditLayerStackIndex != INDEX_NONE && (EditLayerStackIndex < 0 || EditLayerStackIndex > NumEditLayers))
	{
		RaiseError(FString::Printf(TEXT("stack index %d is out of range. Use 0 to %d, or -1 for the top of the stack."),
			EditLayerStackIndex, NumEditLayers));
		return NAME_None;
	}

	const FName RequestedName = EditLayerName.IsNone() ? FName(EditLayerClass.GetDefaultObject()->GetDefaultName()) : EditLayerName;
	const FGuid ActiveEditLayerGuid = GetActiveEditLayerGuid(Landscape);

	FScopedTransaction Transaction(LOCTEXT("CreateEditLayer", "Create Edit Layer"));
	int32 NewEditLayerIndex = Landscape->CreateLayer(RequestedName, EditLayerClass);
	if (NewEditLayerIndex == INDEX_NONE)
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' refused to create the edit layer."), *Landscape->GetActorNameOrLabel()));
		return NAME_None;
	}

	if (EditLayerStackIndex != INDEX_NONE && EditLayerStackIndex != NewEditLayerIndex)
	{
		// Both indices were validated above and the new layer is always last, so ReorderLayer cannot fail.
		verify(Landscape->ReorderLayer(NewEditLayerIndex, EditLayerStackIndex));
		NewEditLayerIndex = EditLayerStackIndex;
		SelectEditLayerOrFallbackToDefault(Landscape, ActiveEditLayerGuid);
	}

	return Landscape->GetEditLayerConst(NewEditLayerIndex)->GetName();
}

TArray<FName> ULandscapeEditorSubsystem::GetEditLayerNames(ALandscape* Landscape) const
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	TArray<FName> EditLayerNames;
	if (RaiseErrorIfLandscapeIsInvalid(Landscape))
	{
		return EditLayerNames;
	}

	const TArray<const ULandscapeEditLayerBase*> EditLayers = Landscape->GetEditLayersConst();
	EditLayerNames.Reserve(EditLayers.Num());
	for (const ULandscapeEditLayerBase* EditLayer : EditLayers)
	{
		EditLayerNames.Add(EditLayer->GetName());
	}
	return EditLayerNames;
}

TSubclassOf<ULandscapeEditLayerBase> ULandscapeEditorSubsystem::GetEditLayerType(ALandscape* Landscape, FName EditLayerName) const
{
	const ULandscapeEditLayerBase* EditLayer = UE::Landscape::EditorSubsystem::Private::FindEditLayerOrRaise(Landscape, EditLayerName);
	return EditLayer ? EditLayer->GetClass() : nullptr;
}

int32 ULandscapeEditorSubsystem::GetEditLayerIndex(ALandscape* Landscape, FName EditLayerName) const
{
	return UE::Landscape::EditorSubsystem::Private::FindEditLayerIndexOrRaise(Landscape, EditLayerName);
}

void ULandscapeEditorSubsystem::RenameEditLayer(ALandscape* Landscape, FName EditLayerName, FName NewEditLayerName)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	if (NewEditLayerName.IsNone())
	{
		RaiseError(TEXT("the new edit layer name must not be None."));
		return;
	}

	// Edit layer names compare case-insensitively, so a case-only change is a no-op like SetName treats it.
	ULandscapeEditLayerBase* EditLayer = Landscape->GetEditLayer(EditLayerIndex);
	if (NewEditLayerName == EditLayer->GetName())
	{
		return;
	}

	if (RaiseErrorIfEditLayerIsLocked(EditLayer))
	{
		return;
	}

	// SetName silently ignores a name that is already taken.
	if (!Landscape->IsLayerNameUnique(NewEditLayerName))
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' already has an edit layer named '%s'."),
			*Landscape->GetActorNameOrLabel(), *NewEditLayerName.ToString()));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RenameEditLayer", "Rename Edit Layer"));
	EditLayer->SetName(NewEditLayerName, /*bInModify = */true);
}

void ULandscapeEditorSubsystem::DeleteEditLayer(ALandscape* Landscape, FName EditLayerName)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	if (Landscape->GetEditLayersConst().Num() <= 1)
	{
		RaiseError(FString::Printf(TEXT("'%s' is the only edit layer of landscape '%s'; the last edit layer can't be deleted."),
			*EditLayerName.ToString(), *Landscape->GetActorNameOrLabel()));
		return;
	}

	if (RaiseErrorIfEditLayerIsLocked(Landscape->GetEditLayerConst(EditLayerIndex)))
	{
		return;
	}

	// Keep the active edit layer; if it is the one being deleted, the one below it (or the new bottom one) takes over, as in the editor UI.
	FGuid ActiveEditLayerGuid = GetActiveEditLayerGuid(Landscape);
	if (ActiveEditLayerGuid == Landscape->GetEditLayerConst(EditLayerIndex)->GetGuid())
	{
		ActiveEditLayerGuid = Landscape->GetEditLayerConst(EditLayerIndex > 0 ? EditLayerIndex - 1 : 1)->GetGuid();
	}

	const FScopedTransaction Transaction(LOCTEXT("DeleteEditLayer", "Delete Edit Layer"));
	if (!Landscape->DeleteLayer(EditLayerIndex))
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' refused to delete edit layer '%s'."),
			*Landscape->GetActorNameOrLabel(), *EditLayerName.ToString()));
		return;
	}

	// DeleteLayer moves the selection to the edit layer below the deleted one even when another one was active.
	SelectEditLayerOrFallbackToDefault(Landscape, ActiveEditLayerGuid);
}

void ULandscapeEditorSubsystem::MoveEditLayer(ALandscape* Landscape, FName EditLayerName, int32 NewEditLayerStackIndex)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	const int32 NumEditLayers = Landscape->GetEditLayersConst().Num();
	if (NewEditLayerStackIndex < 0 || NewEditLayerStackIndex >= NumEditLayers)
	{
		RaiseError(FString::Printf(TEXT("stack index %d is out of range. Use 0 (bottom) to %d (top)."), NewEditLayerStackIndex, NumEditLayers - 1));
		return;
	}

	if (NewEditLayerStackIndex == EditLayerIndex)
	{
		return;
	}

	if (RaiseErrorIfEditLayerIsLocked(Landscape->GetEditLayerConst(EditLayerIndex)))
	{
		return;
	}

	const FGuid ActiveEditLayerGuid = GetActiveEditLayerGuid(Landscape);

	const FScopedTransaction Transaction(LOCTEXT("MoveEditLayer", "Move Edit Layer"));
	if (!Landscape->ReorderLayer(EditLayerIndex, NewEditLayerStackIndex))
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' refused to move edit layer '%s'."),
			*Landscape->GetActorNameOrLabel(), *EditLayerName.ToString()));
		return;
	}

	SelectEditLayerOrFallbackToDefault(Landscape, ActiveEditLayerGuid);
}

bool ULandscapeEditorSubsystem::IsEditLayerVisible(ALandscape* Landscape, FName EditLayerName) const
{
	const ULandscapeEditLayerBase* EditLayer = UE::Landscape::EditorSubsystem::Private::FindEditLayerOrRaise(Landscape, EditLayerName);
	return EditLayer && EditLayer->IsVisible();
}

void ULandscapeEditorSubsystem::SetEditLayerVisible(ALandscape* Landscape, FName EditLayerName, bool bVisible)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	ULandscapeEditLayerBase* EditLayer = Landscape->GetEditLayer(EditLayerIndex);
	if (RaiseErrorIfEditLayerIsLocked(EditLayer))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetEditLayerVisible", "Set Edit Layer Visibility"));
	EditLayer->SetVisible(bVisible, /*bInModify = */true);
}

bool ULandscapeEditorSubsystem::IsEditLayerLocked(ALandscape* Landscape, FName EditLayerName) const
{
	const ULandscapeEditLayerBase* EditLayer = UE::Landscape::EditorSubsystem::Private::FindEditLayerOrRaise(Landscape, EditLayerName);
	return EditLayer && EditLayer->IsLocked();
}

void ULandscapeEditorSubsystem::SetEditLayerLocked(ALandscape* Landscape, FName EditLayerName, bool bLocked)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetEditLayerLocked", "Set Edit Layer Locked"));
	Landscape->GetEditLayer(EditLayerIndex)->SetLocked(bLocked, /*bInModify = */true);
}

bool ULandscapeEditorSubsystem::SupportsEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const
{
	return UE::Landscape::EditorSubsystem::Private::SupportsEditLayerAlpha(Landscape, EditLayerName, ELandscapeToolTargetType::Heightmap);
}

float ULandscapeEditorSubsystem::GetEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const
{
	return UE::Landscape::EditorSubsystem::Private::GetEditLayerAlpha(Landscape, EditLayerName, ELandscapeToolTargetType::Heightmap);
}

void ULandscapeEditorSubsystem::SetEditLayerHeightmapAlpha(ALandscape* Landscape, FName EditLayerName, float Alpha)
{
	UE::Landscape::EditorSubsystem::Private::SetEditLayerAlpha(Landscape, EditLayerName,
		ELandscapeToolTargetType::Heightmap, Alpha, LOCTEXT("SetEditLayerHeightmapAlpha", "Set Edit Layer Heightmap Alpha"));
}

bool ULandscapeEditorSubsystem::SupportsEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const
{
	return UE::Landscape::EditorSubsystem::Private::SupportsEditLayerAlpha(Landscape, EditLayerName, ELandscapeToolTargetType::Weightmap);
}

float ULandscapeEditorSubsystem::GetEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName) const
{
	return UE::Landscape::EditorSubsystem::Private::GetEditLayerAlpha(Landscape, EditLayerName, ELandscapeToolTargetType::Weightmap);
}

void ULandscapeEditorSubsystem::SetEditLayerWeightmapAlpha(ALandscape* Landscape, FName EditLayerName, float Alpha)
{
	UE::Landscape::EditorSubsystem::Private::SetEditLayerAlpha(Landscape, EditLayerName,
		ELandscapeToolTargetType::Weightmap, Alpha, LOCTEXT("SetEditLayerWeightmapAlpha", "Set Edit Layer Weightmap Alpha"));
}

void ULandscapeEditorSubsystem::SetActiveEditLayer(ALandscape* Landscape, FName EditLayerName)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const int32 EditLayerIndex = FindEditLayerIndexOrRaise(Landscape, EditLayerName);
	if (EditLayerIndex == INDEX_NONE)
	{
		return;
	}

	// No transaction: the selection is transient editor state, and the editor UI doesn't transact it either.
	SelectEditLayer(Landscape, EditLayerIndex);
}

FName ULandscapeEditorSubsystem::GetActiveEditLayer(ALandscape* Landscape) const
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	if (RaiseErrorIfLandscapeIsInvalid(Landscape))
	{
		return NAME_None;
	}

	return Landscape->GetEditLayerConst(Landscape->GetSelectedEditLayerIndex())->GetName();
}

#undef LOCTEXT_NAMESPACE
