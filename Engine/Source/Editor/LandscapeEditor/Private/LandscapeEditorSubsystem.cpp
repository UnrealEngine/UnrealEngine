// Copyright Epic Games, Inc. All Rights Reserved.

#include "LandscapeEditorSubsystem.h"

#include "Algo/Find.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Landscape.h"
#include "LandscapeConfigHelper.h"
#include "LandscapeEdMode.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeEditorModule.h"
#include "LandscapeEditorObject.h"
#include "LandscapeEditorPrivate.h"
#include "LandscapeEditTypes.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeProxy.h"
#include "LandscapeSettings.h"
#include "LandscapeSubsystem.h"
#include "LandscapeUtils.h"
#include "Logging/LogMacros.h"
#include "Materials/MaterialInterface.h"
#include "Math/Interval.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/Stack.h"
#include "UObject/UObjectGlobals.h"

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

	/** Returns the editor world, or raises and returns null. */
	UWorld* FindEditorWorldOrRaise()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (World == nullptr)
		{
			RaiseError(TEXT("there is no editor world."));
		}
		return World;
	}

	ULandscapeSubsystem* FindLandscapeSubsystemOrRaise()
	{
		const UWorld* World = FindEditorWorldOrRaise();
		if (World == nullptr)
		{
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

	/** Returns the landscape's info, or raises and returns null. */
	ULandscapeInfo* FindLandscapeInfoOrRaise(const ALandscape* Landscape)
	{
		if (RaiseErrorIfLandscapeIsInvalid(Landscape))
		{
			return nullptr;
		}

		ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
		if (LandscapeInfo == nullptr)
		{
			RaiseError(FString::Printf(TEXT("landscape '%s' has no landscape info; it has not been registered with the world."), *Landscape->GetActorNameOrLabel()));
		}
		return LandscapeInfo;
	}

	/** Returns the inclusive vertex extent of the loaded components, or raises and returns false when none is loaded. */
	bool GetLoadedExtentOrRaise(const ULandscapeInfo* LandscapeInfo, FIntRect& OutExtent)
	{
		if (!LandscapeInfo->GetLandscapeExtent(OutExtent.Min.X, OutExtent.Min.Y, OutExtent.Max.X, OutExtent.Max.Y))
		{
			const ALandscape* LandscapeActor = LandscapeInfo->LandscapeActor.Get();
			RaiseError(FString::Printf(TEXT("landscape '%s' has no loaded components."), LandscapeActor ? *LandscapeActor->GetActorNameOrLabel() : TEXT("None")));
			return false;
		}
		return true;
	}

	/** Raises and returns true when part of a World Partition landscape is not loaded, so an edit of its weight data would miss the unloaded proxies. */
	bool RaiseErrorIfLandscapeHasUnloadedComponents(const ULandscapeInfo* LandscapeInfo, const TCHAR* Action)
	{
		const FIntRect CompleteExtent = LandscapeInfo->GetCompleteLandscapeExtent();
		if (LandscapeInfo->HasUnloadedComponentsInRegion(CompleteExtent.Min.X, CompleteExtent.Min.Y, CompleteExtent.Max.X, CompleteExtent.Max.Y))
		{
			const ALandscape* LandscapeActor = LandscapeInfo->LandscapeActor.Get();
			RaiseError(FString::Printf(TEXT("landscape '%s' has unloaded streaming proxies. Load the whole landscape before %s."),
				LandscapeActor ? *LandscapeActor->GetActorNameOrLabel() : TEXT("None"), Action));
			return true;
		}
		return false;
	}

	/** Raises and returns true when the landscape file formats, which report nothing themselves, left no file behind. */
	bool RaiseErrorIfFileWasNotWritten(const FString& FilePath)
	{
		if (IFileManager::Get().FileSize(*FilePath) <= 0)
		{
			RaiseError(FString::Printf(TEXT("'%s' could not be written."), *FilePath));
			return true;
		}
		return false;
	}

	bool IsValidQuadsPerSection(int32 QuadsPerSection)
	{
		return Algo::Find(FLandscapeConfig::SubsectionSizeQuadsValues, QuadsPerSection) != nullptr;
	}

	bool IsValidSectionsPerComponent(int32 SectionsPerComponent)
	{
		return Algo::Find(FLandscapeConfig::NumSectionValues, SectionsPerComponent) != nullptr;
	}

	FString JoinValues(TArrayView<const int32> Values)
	{
		return FString::JoinBy(Values, TEXT(", "), [](int32 Value) { return FString::FromInt(Value); });
	}

	/** The New Landscape panel's size rule: whole components, at most MaxComponents per axis and at most 8192 vertices per axis. */
	constexpr int32 MaxLandscapeQuadsPerAxis = 8191;

	/** Raises and returns true unless the layout is one the New Landscape panel accepts, including the restrictive-mode resolution limits. */
	bool RaiseErrorIfConfigurationIsInvalid(FIntPoint ComponentCount, int32 SectionsPerComponent, int32 QuadsPerSection)
	{
		if (!IsValidQuadsPerSection(QuadsPerSection))
		{
			RaiseError(FString::Printf(TEXT("quads per section %d is not valid. Use one of %s."), QuadsPerSection, *JoinValues(FLandscapeConfig::SubsectionSizeQuadsValues)));
			return true;
		}

		if (!IsValidSectionsPerComponent(SectionsPerComponent))
		{
			RaiseError(FString::Printf(TEXT("sections per component %d is not valid. Use one of %s."), SectionsPerComponent, *JoinValues(FLandscapeConfig::NumSectionValues)));
			return true;
		}

		const int32 QuadsPerComponent = SectionsPerComponent * QuadsPerSection;
		const int32 MaxComponents = FMath::Min(UE::Landscape::Editor::Private::GetMaxSizeInComponents(), MaxLandscapeQuadsPerAxis / QuadsPerComponent);
		if (ComponentCount.X < 1 || ComponentCount.Y < 1 || ComponentCount.X > MaxComponents || ComponentCount.Y > MaxComponents)
		{
			RaiseError(FString::Printf(TEXT("component count %dx%d is out of range. With %d quads per component, use 1 to %d per axis."),
				ComponentCount.X, ComponentCount.Y, QuadsPerComponent, MaxComponents));
			return true;
		}

		const ULandscapeSettings* Settings = GetDefault<ULandscapeSettings>();
		if (Settings->IsLandscapeResolutionRestricted())
		{
			const FIntPoint Resolution(ComponentCount.X * QuadsPerComponent + 1, ComponentCount.Y * QuadsPerComponent + 1);
			if (Resolution.X > Settings->GetSideResolutionLimit() || Resolution.Y > Settings->GetSideResolutionLimit()
				|| Resolution.X * Resolution.Y > Settings->GetTotalResolutionLimit())
			{
				RaiseError(FString::Printf(TEXT("resolution %dx%d exceeds this project's landscape limit of %d vertices per axis and %d in total."),
					Resolution.X, Resolution.Y, Settings->GetSideResolutionLimit(), Settings->GetTotalResolutionLimit()));
				return true;
			}
		}

		return false;
	}

	/** Raises and returns true when a per-proxy export is requested in a world without streaming proxies. The landscape must already be known to be in the editor world. */
	bool RaiseErrorIfTiledExportIsUnsupported(bool bSingleFile)
	{
		if (bSingleFile)
		{
			return false;
		}

		const ULandscapeSubsystem* LandscapeSubsystem = FindLandscapeSubsystemOrRaise();
		if (LandscapeSubsystem == nullptr)
		{
			return true;
		}

		if (!LandscapeSubsystem->IsGridBased())
		{
			RaiseError(TEXT("tiled export (SingleFile=False) needs a World Partition landscape. This world is not partitioned; export a single file."));
			return true;
		}
		return false;
	}

	/** Returns the target layer's settings, or raises and returns null. */
	const FLandscapeTargetLayerSettings* FindTargetLayerOrRaise(const ALandscape* Landscape, FName PaintLayerName)
	{
		if (RaiseErrorIfLandscapeIsInvalid(Landscape))
		{
			return nullptr;
		}

		const FLandscapeTargetLayerSettings* TargetLayer = Landscape->GetTargetLayers().Find(PaintLayerName);
		if (TargetLayer == nullptr)
		{
			RaiseError(FString::Printf(TEXT("landscape '%s' has no target layer named '%s'. Call GetTargetLayerNames() to list them."),
				*Landscape->GetActorNameOrLabel(), *PaintLayerName.ToString()));
		}
		return TargetLayer;
	}

	/** Returns the target layer's layer info, or raises and returns null when the target layer is unknown or has no layer info yet. */
	ULandscapeLayerInfoObject* FindTargetLayerInfoOrRaise(const ALandscape* Landscape, FName PaintLayerName)
	{
		const FLandscapeTargetLayerSettings* TargetLayer = FindTargetLayerOrRaise(Landscape, PaintLayerName);
		if (TargetLayer == nullptr)
		{
			return nullptr;
		}

		if (TargetLayer->LayerInfoObj == nullptr)
		{
			RaiseError(FString::Printf(TEXT("target layer '%s' has no layer info. Call CreateTargetLayerInfo() and SetTargetLayerInfo() first."), *PaintLayerName.ToString()));
			return nullptr;
		}
		return TargetLayer->LayerInfoObj;
	}

	/** Raises and returns true unless LayerInfo is null or can be assigned to the named target layer of this landscape. */
	bool RaiseErrorIfLayerInfoDoesNotFitTargetLayer(const ALandscape* Landscape, FName PaintLayerName, const ULandscapeLayerInfoObject* LayerInfo)
	{
		if (LayerInfo == nullptr)
		{
			return false;
		}

		if (LayerInfo->GetLayerName() != PaintLayerName)
		{
			RaiseError(FString::Printf(TEXT("layer info '%s' is for layer '%s', not '%s'. Create one with CreateTargetLayerInfo('%s')."),
				*LayerInfo->GetName(), *LayerInfo->GetLayerName().ToString(), *PaintLayerName.ToString(), *PaintLayerName.ToString()));
			return true;
		}

		for (const TPair<FName, FLandscapeTargetLayerSettings>& TargetLayer : Landscape->GetTargetLayers())
		{
			if (TargetLayer.Value.LayerInfoObj == LayerInfo && TargetLayer.Key != PaintLayerName)
			{
				RaiseError(FString::Printf(TEXT("layer info '%s' is already used by target layer '%s' of landscape '%s'."),
					*LayerInfo->GetName(), *TargetLayer.Key.ToString(), *Landscape->GetActorNameOrLabel()));
				return true;
			}
		}
		return false;
	}

	/** Returns the guid the data interface should read for EditLayerName (empty for the merged result), or raises and returns false. */
	bool FindExportLayerGuidOrRaise(const ALandscape* Landscape, FName EditLayerName, FGuid& OutLayerGuid)
	{
		if (EditLayerName.IsNone())
		{
			if (!Landscape->IsUpToDate())
			{
				RaiseError(FString::Printf(TEXT("landscape '%s' is still updating its merged result. Retry a few frames later, or export an edit layer by name."),
					*Landscape->GetActorNameOrLabel()));
				return false;
			}
			OutLayerGuid.Invalidate();
			return true;
		}

		const ULandscapeEditLayerBase* EditLayer = FindEditLayerOrRaise(Landscape, EditLayerName);
		if (EditLayer == nullptr)
		{
			return false;
		}

		if (!EditLayer->NeedsPersistentTextures())
		{
			RaiseError(FString::Printf(TEXT("edit layer '%s' of type %s has no stored data to export; it is computed. Export the merged result with EditLayerName=None instead."),
				*EditLayerName.ToString(), *EditLayer->GetClass()->GetName()));
			return false;
		}

		OutLayerGuid = EditLayer->GetGuid();
		return true;
	}

	/** Raises and returns true unless FilePath has an extension a registered landscape file format exports and its folder exists or could be created. */
	bool RaiseErrorIfExportFileIsInvalid(const FString& FilePath, bool bHeightmap)
	{
		if (FilePath.IsEmpty())
		{
			RaiseError(TEXT("the file path is empty."));
			return true;
		}

		const ILandscapeEditorModule& LandscapeEditorModule = FModuleManager::GetModuleChecked<ILandscapeEditorModule>("LandscapeEditor");
		const FString Extension = FPaths::GetExtension(FilePath, /*bIncludeDot = */true);
		const bool bHasFormat = bHeightmap
			? LandscapeEditorModule.GetHeightmapFormatByExtension(*Extension) != nullptr
			: LandscapeEditorModule.GetWeightmapFormatByExtension(*Extension) != nullptr;
		if (!bHasFormat)
		{
			RaiseError(FString::Printf(TEXT("'%s' has no %s file format for extension '%s'. Use %s."),
				*FilePath, bHeightmap ? TEXT("heightmap") : TEXT("weightmap"), *Extension, bHeightmap ? TEXT(".png, .r16 or .raw") : TEXT(".png, .r8 or .raw")));
			return true;
		}

		if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), /*Tree = */true))
		{
			RaiseError(FString::Printf(TEXT("the folder of '%s' can't be created."), *FilePath));
			return true;
		}
		return false;
	}

	/** Runs Export once for the whole loaded extent, or once per proxy with the Import/Export tool's _x<N>_y<M> file naming, and raises for a file that was not written. */
	void ExportPerProxyOrWhole(ALandscape* Landscape, ULandscapeInfo* LandscapeInfo, const FString& FilePath, bool bSingleFile,
		TFunctionRef<void(const FString& Filename, const FIntRect& ExportRegion)> Export)
	{
		// A file left by an earlier export would hide a failed write.
		auto ExportAndCheck = [&Export](const FString& Filename, const FIntRect& ExportRegion)
		{
			IFileManager::Get().Delete(*Filename, /*RequireExists = */false, /*EvenReadOnly = */false, /*Quiet = */true);
			Export(Filename, ExportRegion);
			return !RaiseErrorIfFileWasNotWritten(Filename);
		};

		if (bSingleFile)
		{
			FIntRect ExportRegion;
			if (GetLoadedExtentOrRaise(LandscapeInfo, ExportRegion))
			{
				ExportAndCheck(FilePath, ExportRegion);
			}
			return;
		}

		const FIntRect LandscapeExtent = LandscapeInfo->GetCompleteLandscapeExtent();
		const int32 GridSize = static_cast<int32>(Landscape->GetGridSize());
		const FString BaseFilename = FPaths::GetBaseFilename(FilePath, /*bRemovePath = */false);
		const FString Extension = FPaths::GetExtension(FilePath, /*bIncludeDot = */true);
		LandscapeInfo->ForEachLandscapeProxy([&LandscapeExtent, GridSize, &BaseFilename, &Extension, LandscapeInfo, &ExportAndCheck](ALandscapeProxy* LandscapeProxy)
		{
			FIntRect ExportRegion;
			if (LandscapeInfo->GetLandscapeExtent(LandscapeProxy, ExportRegion))
			{
				const FIntPoint FileOffset((ExportRegion.Min.X - LandscapeExtent.Min.X) / GridSize, (ExportRegion.Min.Y - LandscapeExtent.Min.Y) / GridSize);
				// The row and column shared with the next proxy belong to that proxy's file.
				ExportRegion.Max.X -= 1;
				ExportRegion.Max.Y -= 1;
				return ExportAndCheck(FString::Printf(TEXT("%s_x%d_y%d%s"), *BaseFilename, FileOffset.X, FileOffset.Y, *Extension), ExportRegion);
			}
			return true;
		});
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

ALandscape* ULandscapeEditorSubsystem::CreateLandscape(
	FVector Location,
	FRotator Rotation,
	FVector Scale,
	FIntPoint ComponentCount,
	int32 SectionsPerComponent,
	int32 QuadsPerSection,
	UMaterialInterface* Material,
	int32 WorldPartitionGridSize)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	UWorld* World = FindEditorWorldOrRaise();
	if (World == nullptr)
	{
		return nullptr;
	}

	const ULevel* CurrentLevel = World->GetCurrentLevel();
	if (CurrentLevel == nullptr || !CurrentLevel->bIsVisible)
	{
		RaiseError(TEXT("the current level is not visible. Landscapes are created in the current level."));
		return nullptr;
	}

	ULandscapeSubsystem* LandscapeSubsystem = FindLandscapeSubsystemOrRaise();
	if (LandscapeSubsystem == nullptr)
	{
		return nullptr;
	}

	if (RaiseErrorIfConfigurationIsInvalid(ComponentCount, SectionsPerComponent, QuadsPerSection))
	{
		return nullptr;
	}

	if (FMath::IsNearlyZero(Scale.X) || FMath::IsNearlyZero(Scale.Y) || FMath::IsNearlyZero(Scale.Z))
	{
		RaiseError(FString::Printf(TEXT("scale (%g, %g, %g) must be non-zero on every axis."), Scale.X, Scale.Y, Scale.Z));
		return nullptr;
	}

	if (LandscapeSubsystem->IsGridBased())
	{
		// Larger landscapes need landscape regions, which save the level and every proxy and can't be undone.
		const int32 RegionSize = static_cast<int32>(GetDefault<ULandscapeEditorObject>()->WorldPartitionRegionSize);
		if (ComponentCount.X > RegionSize || ComponentCount.Y > RegionSize)
		{
			RaiseError(FString::Printf(TEXT("component count %dx%d exceeds %d per axis, the largest World Partition landscape that can be created without landscape regions."),
				ComponentCount.X, ComponentCount.Y, RegionSize));
			return nullptr;
		}

		if (WorldPartitionGridSize < 1 || WorldPartitionGridSize > 16)
		{
			RaiseError(FString::Printf(TEXT("World Partition grid size %d is out of range. Use 1 to 16 components per streaming proxy."), WorldPartitionGridSize));
			return nullptr;
		}
	}

	if (Material == nullptr)
	{
		Material = GetDefault<ULandscapeSettings>()->GetDefaultLandscapeMaterial().LoadSynchronous();
	}

	const int32 QuadsPerComponent = SectionsPerComponent * QuadsPerSection;
	const FIntPoint Resolution(ComponentCount.X * QuadsPerComponent + 1, ComponentCount.Y * QuadsPerComponent + 1);

	// One target layer per material layer, without layer info and without data, as the New Landscape panel creates them.
	TArray<FLandscapeImportLayerInfo> ImportLayers;
	if (Material != nullptr)
	{
		for (const FName LayerName : UE::Landscape::RetrieveTargetLayerNamesFromMaterial(Material, /*bIncludeVisibilityLayer = */false))
		{
			ImportLayers.AddDefaulted_GetRef().LayerName = LayerName;
		}
	}

	// An empty height array imports a flat landscape at mid height.
	TMap<FGuid, TArray<uint16>> HeightDataPerLayer;
	HeightDataPerLayer.Add(FGuid());
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayerDataPerLayer;
	MaterialLayerDataPerLayer.Add(FGuid(), ImportLayers);

	const FScopedTransaction Transaction(LOCTEXT("CreateLandscape", "Create Landscape"));

	// Location is the centre; the actor sits at the min corner, as in the New Landscape panel.
	const FVector Offset = FTransform(Rotation, FVector::ZeroVector, Scale).TransformVector(
		FVector(-ComponentCount.X * QuadsPerComponent / 2.0, -ComponentCount.Y * QuadsPerComponent / 2.0, 0.0));
	ALandscape* Landscape = World->SpawnActor<ALandscape>(Location + Offset, Rotation);
	if (Landscape == nullptr)
	{
		RaiseError(TEXT("the editor world refused to spawn a landscape actor."));
		return nullptr;
	}

	Landscape->LandscapeMaterial = Material;
	Landscape->SetActorRelativeScale3D(Scale);
	Landscape->StaticLightingLOD = FMath::DivideAndRoundUp(FMath::CeilLogTwo((Resolution.X * Resolution.Y) / (2048 * 2048) + 1), static_cast<uint32>(2));
	Landscape->Import(FGuid::NewGuid(), 0, 0, Resolution.X - 1, Resolution.Y - 1, SectionsPerComponent, QuadsPerSection, HeightDataPerLayer, TEXT(""),
		MaterialLayerDataPerLayer, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());

	ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
	check(LandscapeInfo);

	FActorLabelUtilities::SetActorLabelUnique(Landscape, ALandscape::StaticClass()->GetName());
	LandscapeInfo->UpdateLayerInfoMap(Landscape);
	for (const FLandscapeImportLayerInfo& ImportLayer : ImportLayers)
	{
		Landscape->AddTargetLayer(ImportLayer.LayerName, FLandscapeTargetLayerSettings());
	}

	LandscapeSubsystem->ChangeGridSize(LandscapeInfo, static_cast<uint32>(WorldPartitionGridSize));
	return Landscape;
}

void ULandscapeEditorSubsystem::DeleteLandscape(ALandscape* Landscape)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	if (LandscapeInfo == nullptr)
	{
		return;
	}

	if (RaiseErrorIfLandscapeHasUnloadedComponents(LandscapeInfo, TEXT("deleting it")))
	{
		return;
	}

	TArray<ALandscapeProxy*> StreamingProxies;
	LandscapeInfo->ForEachLandscapeProxy([Landscape, &StreamingProxies](ALandscapeProxy* LandscapeProxy)
	{
		if (LandscapeProxy != Landscape)
		{
			StreamingProxies.Add(LandscapeProxy);
		}
		return true;
	});

	UWorld* World = Landscape->GetWorld();
	const FScopedTransaction Transaction(LOCTEXT("DeleteLandscape", "Delete Landscape"));
	for (ALandscapeProxy* StreamingProxy : StreamingProxies)
	{
		World->EditorDestroyActor(StreamingProxy, /*bShouldModifyLevel = */true);
	}
	World->EditorDestroyActor(Landscape, /*bShouldModifyLevel = */true);
}

FIntPoint ULandscapeEditorSubsystem::GetLandscapeComponentCount(ALandscape* Landscape) const
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	FIntRect Extent;
	if (LandscapeInfo == nullptr || !GetLoadedExtentOrRaise(LandscapeInfo, Extent))
	{
		return FIntPoint::ZeroValue;
	}
	return FIntPoint(Extent.Width() / LandscapeInfo->ComponentSizeQuads, Extent.Height() / LandscapeInfo->ComponentSizeQuads);
}

FIntPoint ULandscapeEditorSubsystem::GetLandscapeResolution(ALandscape* Landscape) const
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	const ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	FIntRect Extent;
	if (LandscapeInfo == nullptr || !GetLoadedExtentOrRaise(LandscapeInfo, Extent))
	{
		return FIntPoint::ZeroValue;
	}
	return FIntPoint(Extent.Width() + 1, Extent.Height() + 1);
}

TArray<FName> ULandscapeEditorSubsystem::RetrieveTargetLayerNamesFromMaterial(UMaterialInterface* Material)
{
	if (Material == nullptr)
	{
		UE::Landscape::EditorSubsystem::Private::RaiseError(TEXT("material is None."));
		return TArray<FName>();
	}
	return UE::Landscape::RetrieveTargetLayerNamesFromMaterial(Material, /*bIncludeVisibilityLayer = */false);
}

TArray<FName> ULandscapeEditorSubsystem::GetTargetLayerNames(ALandscape* Landscape) const
{
	TArray<FName> PaintLayerNames;
	if (UE::Landscape::EditorSubsystem::Private::RaiseErrorIfLandscapeIsInvalid(Landscape))
	{
		return PaintLayerNames;
	}

	Landscape->GetTargetLayers().GenerateKeyArray(PaintLayerNames);
	return PaintLayerNames;
}

void ULandscapeEditorSubsystem::AddTargetLayer(ALandscape* Landscape, FName PaintLayerName, ULandscapeLayerInfoObject* LayerInfo)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	if (LandscapeInfo == nullptr)
	{
		return;
	}

	if (PaintLayerName.IsNone())
	{
		RaiseError(TEXT("the target layer name must not be None."));
		return;
	}

	if (Landscape->HasTargetLayer(PaintLayerName))
	{
		RaiseError(FString::Printf(TEXT("landscape '%s' already has a target layer named '%s'."), *Landscape->GetActorNameOrLabel(), *PaintLayerName.ToString()));
		return;
	}

	if (RaiseErrorIfLayerInfoDoesNotFitTargetLayer(Landscape, PaintLayerName, LayerInfo))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddTargetLayer", "Add Target Layer"));
	if (LayerInfo != nullptr)
	{
		LandscapeInfo->CreateTargetLayerSettingsFor(LayerInfo);
	}
	else
	{
		Landscape->AddTargetLayer(PaintLayerName, FLandscapeTargetLayerSettings());
	}
	LandscapeInfo->UpdateLayerInfoMap(Landscape);
}

void ULandscapeEditorSubsystem::RemoveTargetLayer(ALandscape* Landscape, FName PaintLayerName)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	const FLandscapeTargetLayerSettings* TargetLayer = LandscapeInfo ? FindTargetLayerOrRaise(Landscape, PaintLayerName) : nullptr;
	if (TargetLayer == nullptr)
	{
		return;
	}

	ULandscapeLayerInfoObject* LayerInfo = TargetLayer->LayerInfoObj;
	if (LayerInfo != nullptr && RaiseErrorIfLandscapeHasUnloadedComponents(LandscapeInfo, TEXT("removing a target layer")))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveTargetLayer", "Remove Target Layer"));
	if (LayerInfo != nullptr)
	{
		// ULandscapeInfo::DeleteLayer clears only the edit layer being edited, which is none outside Landscape mode, so clear every edit layer first.
		Landscape->ForEachEditLayerConst([LandscapeInfo, LayerInfo](const ULandscapeEditLayerBase* EditLayer)
		{
			FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo, EditLayer->GetGuid());
			LandscapeEdit.DeleteLayer(LayerInfo);
			return true;
		});
		LandscapeInfo->DeleteLayer(LayerInfo, PaintLayerName);
	}
	else
	{
		Landscape->RemoveTargetLayer(PaintLayerName);
		LandscapeInfo->UpdateLayerInfoMap(Landscape);
	}
}

ULandscapeLayerInfoObject* ULandscapeEditorSubsystem::GetTargetLayerInfo(ALandscape* Landscape, FName PaintLayerName) const
{
	const FLandscapeTargetLayerSettings* TargetLayer = UE::Landscape::EditorSubsystem::Private::FindTargetLayerOrRaise(Landscape, PaintLayerName);
	return TargetLayer ? TargetLayer->LayerInfoObj.Get() : nullptr;
}

void ULandscapeEditorSubsystem::SetTargetLayerInfo(ALandscape* Landscape, FName PaintLayerName, ULandscapeLayerInfoObject* LayerInfo)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	const FLandscapeTargetLayerSettings* TargetLayer = LandscapeInfo ? FindTargetLayerOrRaise(Landscape, PaintLayerName) : nullptr;
	if (TargetLayer == nullptr)
	{
		return;
	}

	if (RaiseErrorIfLayerInfoDoesNotFitTargetLayer(Landscape, PaintLayerName, LayerInfo))
	{
		return;
	}

	ULandscapeLayerInfoObject* CurrentLayerInfo = TargetLayer->LayerInfoObj;
	if (CurrentLayerInfo == LayerInfo)
	{
		return;
	}

	if (CurrentLayerInfo != nullptr && RaiseErrorIfLandscapeHasUnloadedComponents(LandscapeInfo, TEXT("changing its layer info")))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetTargetLayerInfo", "Set Target Layer Info"));
	if (CurrentLayerInfo != nullptr)
	{
		// Moves the weight data to the new layer info, or deletes it when LayerInfo is null, and refreshes the layer info map.
		LandscapeInfo->ReplaceLayer(CurrentLayerInfo, LayerInfo);
	}
	else
	{
		const int32 LayerIndex = LandscapeInfo->GetLayerInfoIndex(PaintLayerName);
		if (LayerIndex != INDEX_NONE)
		{
			LandscapeInfo->Layers[LayerIndex].LayerInfoObj = LayerInfo;
		}
		LandscapeInfo->CreateTargetLayerSettingsFor(LayerInfo);
		LandscapeInfo->UpdateLayerInfoMap(Landscape);
	}
}

ULandscapeLayerInfoObject* ULandscapeEditorSubsystem::CreateTargetLayerInfo(FName PaintLayerName, const FString& FolderPath)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	if (PaintLayerName.IsNone())
	{
		RaiseError(TEXT("the target layer name must not be None."));
		return nullptr;
	}

	FString Folder = FolderPath;
	if (Folder.IsEmpty())
	{
		const UWorld* World = FindEditorWorldOrRaise();
		if (World == nullptr)
		{
			return nullptr;
		}
		Folder = UE::Landscape::GetSharedAssetsPath(World->GetCurrentLevel());
	}
	Folder.RemoveFromEnd(TEXT("/"));

	const FString AssetName = ObjectTools::SanitizeInvalidChars(PaintLayerName.ToString(), INVALID_LONGPACKAGE_CHARACTERS) + TEXT("_LayerInfo");
	const FString PackageName = Folder / AssetName;
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		RaiseError(FString::Printf(TEXT("'%s' is not a valid content folder. Use a mounted path such as '/Game/Landscape'."), *Folder));
		return nullptr;
	}

	if (!IAssetTools::Get().AllPassWritableFolderFilter({ Folder }))
	{
		RaiseError(FString::Printf(TEXT("folder '%s' is not writable in this project."), *Folder));
		return nullptr;
	}

	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName) != nullptr)
	{
		RaiseError(FString::Printf(TEXT("asset '%s' already exists. Load it with EditorAssetLibrary.load_asset() or choose another folder."), *PackageName));
		return nullptr;
	}

	// Asset creation is deliberately not transactional: the engine avoids RF_Transactional on a new asset so undo can't mark it as garbage.
	ULandscapeLayerInfoObject* LayerInfo = UE::Landscape::CreateTargetLayerInfo(PaintLayerName, Folder, AssetName);
	if (LayerInfo == nullptr)
	{
		RaiseError(FString::Printf(TEXT("the layer info asset '%s' could not be created."), *PackageName));
	}
	return LayerInfo;
}

FString ULandscapeEditorSubsystem::GetTargetLayerInfoDefaultFolder() const
{
	const UWorld* World = UE::Landscape::EditorSubsystem::Private::FindEditorWorldOrRaise();
	if (World == nullptr)
	{
		return FString();
	}

	FString Folder = UE::Landscape::GetSharedAssetsPath(World->GetCurrentLevel());
	Folder.RemoveFromEnd(TEXT("/"));
	return Folder;
}

void ULandscapeEditorSubsystem::ExportHeightmapToFile(ALandscape* Landscape, FName EditLayerName, const FString& FilePath, bool bSingleFile)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	FGuid LayerGuid;
	if (LandscapeInfo == nullptr || !FindExportLayerGuidOrRaise(Landscape, EditLayerName, LayerGuid)
		|| RaiseErrorIfExportFileIsInvalid(FilePath, /*bHeightmap = */true) || RaiseErrorIfTiledExportIsUnsupported(bSingleFile))
	{
		return;
	}

	const FScopedSetLandscapeEditingLayer Scope(Landscape, LayerGuid);
	ExportPerProxyOrWhole(Landscape, LandscapeInfo, FilePath, bSingleFile, [LandscapeInfo](const FString& Filename, const FIntRect& ExportRegion)
	{
		LandscapeInfo->ExportHeightmap(Filename, ExportRegion);
	});
}

void ULandscapeEditorSubsystem::ExportWeightmapToFile(ALandscape* Landscape, FName EditLayerName, FName PaintLayerName, const FString& FilePath, bool bSingleFile)
{
	using namespace UE::Landscape::EditorSubsystem::Private;

	ULandscapeInfo* LandscapeInfo = FindLandscapeInfoOrRaise(Landscape);
	ULandscapeLayerInfoObject* LayerInfo = LandscapeInfo ? FindTargetLayerInfoOrRaise(Landscape, PaintLayerName) : nullptr;
	if (LayerInfo == nullptr)
	{
		return;
	}

	FGuid LayerGuid;
	if (!FindExportLayerGuidOrRaise(Landscape, EditLayerName, LayerGuid)
		|| RaiseErrorIfExportFileIsInvalid(FilePath, /*bHeightmap = */false) || RaiseErrorIfTiledExportIsUnsupported(bSingleFile))
	{
		return;
	}

	const FScopedSetLandscapeEditingLayer Scope(Landscape, LayerGuid);
	ExportPerProxyOrWhole(Landscape, LandscapeInfo, FilePath, bSingleFile, [LandscapeInfo, LayerInfo](const FString& Filename, const FIntRect& ExportRegion)
	{
		LandscapeInfo->ExportLayer(LayerInfo, Filename, ExportRegion);
	});
}

#undef LOCTEXT_NAMESPACE
