// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAppToolset.h"

#include "Animation/AnimationAsset.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CollectionManagerModule.h"
#include "CollectionManagerTypes.h"
#include "ContentBrowserModule.h"
#include "ICollectionContainer.h"
#include "ICollectionManager.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SWindow.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "EditorAssetLibrary.h"
#include "EditorModeManager.h"
#include "FolderTreeItem.h"
#include "IContentBrowserSingleton.h"
#include "ILevelEditor.h"
#include "ISceneOutliner.h"
#include "SSceneOutliner.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/EngineBaseTypes.h"
#include "Editor/GroupActor.h"
#include "Engine/LevelBounds.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPhysicsVolume.h"
#include "GameFramework/Info.h"
#include "EngineUtils.h"
#include "Kismet/KismetSystemLibrary.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Modules/ModuleManager.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/ObjectThumbnail.inl"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "PlayInEditorDataTypes.h"
#include "PIEStartupState.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "ShowFlags.h"
#include "Selection.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "BlueprintEditor.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "GraphEditor.h"
#include "IDetailsView.h"
#include "IMaterialEditor.h"
#include "MaterialGraph/MaterialGraph.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkitHost.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Tools/Modes.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/ToolCallAsyncResultImage.h"
#include "ToolsetRegistry/ToolCallAsyncResultImageArray.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "UnrealClient.h"

#include "BitmapAnnotation.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorAppToolset)

DEFINE_LOG_CATEGORY_STATIC(LogEditorToolset, Log, All);

namespace
{
	// Recursively collects descendant widgets whose runtime type name matches TypeName.
	void FindDescendantWidgetsOfType(
		TArray<TSharedRef<SWidget>>& OutWidgets, const TSharedRef<SWidget>& Root, const FString& TypeName)
	{
		FChildren* Children = Root->GetChildren();
		if (!Children)
		{
			return;
		}
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			if (Child->GetTypeAsString() == TypeName)
			{
				OutWidgets.Add(Child);
			}
			FindDescendantWidgetsOfType(OutWidgets, Child, TypeName);
		}
	}

	// Accept either object paths (/Game/Foo.Foo) or package paths (/Game/Foo). For the
	// latter, synthesize the asset name from the package leaf so downstream APIs that
	// require a complete object path can find the entry. Unparseable inputs (folder
	// paths, empty strings, etc.) yield an invalid path.
	FSoftObjectPath NormalizeAssetPath(const FString& InPath)
	{
		FSoftObjectPath Path(InPath);
		if (Path.IsNull() || !Path.GetAssetFName().IsNone())
		{
			return Path;
		}
		const FString AssetName = FPackageName::GetLongPackageAssetName(InPath);
		if (AssetName.IsEmpty())
		{
			return FSoftObjectPath();
		}
		return FSoftObjectPath(FTopLevelAssetPath(Path.GetLongPackageFName(), FName(*AssetName)));
	}


	// Encodes a rendered or cached FObjectThumbnail as a PNG FToolsetImage.
	// Returns an error string when the thumbnail has no valid pixel data. Shared by the
	// live-render (CaptureAssetImage) and cached (GetAssetThumbnails) paths.
	TValueOrError<FToolsetImage, FString> ToolsetImageFromObjectThumbnail(const FObjectThumbnail& Thumbnail, bool bForceOpaque)
	{
		if (!Thumbnail.HasValidImageData())
		{
			return MakeError(FString(TEXT("thumbnail image data was empty or malformed")));
		}

		FToolsetImage Image;
		if (!Image.SetFromImageView(Thumbnail.GetImage(), bForceOpaque))
		{
			return MakeError(FString(TEXT("failed to encode thumbnail image")));
		}
		return MakeValue(MoveTemp(Image));
	}

	// An explicit switch rather than a value-for-value cast, so EEditorShowFlagGroup and EShowFlagGroup
	// need not stay aligned. The static_assert trips when ShowFlags.h adds or removes a group, forcing
	// this mapping to be revisited; unmapped values fall back to PostProcess.
	EEditorShowFlagGroup ToEditorShowFlagGroup(EShowFlagGroup Group)
	{
		static_assert(static_cast<int32>(EEditorShowFlagGroup::Custom) + 1 == SFG_Max,
			"EShowFlagGroup changed; update ToEditorShowFlagGroup and EEditorShowFlagGroup to match ShowFlags.h.");
		switch (Group)
		{
		case SFG_Normal:				return EEditorShowFlagGroup::Normal;
		case SFG_Advanced:				return EEditorShowFlagGroup::Advanced;
		case SFG_PostProcess:			return EEditorShowFlagGroup::PostProcess;
		case SFG_CollisionModes:		return EEditorShowFlagGroup::CollisionModes;
		case SFG_Developer:				return EEditorShowFlagGroup::Developer;
		case SFG_Visualize:				return EEditorShowFlagGroup::Visualize;
		case SFG_LightTypes:			return EEditorShowFlagGroup::LightTypes;
		case SFG_LightingComponents:	return EEditorShowFlagGroup::LightingComponents;
		case SFG_LightingFeatures:		return EEditorShowFlagGroup::LightingFeatures;
		case SFG_Lumen:					return EEditorShowFlagGroup::Lumen;
		case SFG_MegaLights:			return EEditorShowFlagGroup::MegaLights;
		case SFG_Nanite:				return EEditorShowFlagGroup::Nanite;
		case SFG_Hidden:				return EEditorShowFlagGroup::Hidden;
		case SFG_Transient:				return EEditorShowFlagGroup::Transient;
		case SFG_Custom:				return EEditorShowFlagGroup::Custom;
		default:						return EEditorShowFlagGroup::PostProcess;
		}
	}

	// Helper that renders an asset thumbnail and resolves a result.
	// Initiates an async load then polls each tick until the asset is loaded and
	// all compilation (assets and shaders) is complete before rendering.
	class FAssetThumbnailCapture : public TSharedFromThis<FAssetThumbnailCapture>
	{
	public:
		explicit FAssetThumbnailCapture(const FString& InAssetPath) :
			AssetPath(InAssetPath),
			Result(NewObject<UToolCallAsyncResultImage>()),
			StartTime(FPlatformTime::Seconds())
		{
		}
		~FAssetThumbnailCapture() = default;

		static TStrongObjectPtr<UToolCallAsyncResultImage> Start(const FString& InAssetPath)
		{
			return MakeShared<FAssetThumbnailCapture>(InAssetPath)->StartCapture();
		}

	private:
		TStrongObjectPtr<UToolCallAsyncResultImage> StartCapture()
		{
			// Initiate async load; the ticker polls for completion.
			StreamableHandle = UAssetManager::Get().GetStreamableManager().RequestAsyncLoad(
				FSoftObjectPath(AssetPath), FStreamableDelegate());
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda(
					[This = AsShared().ToSharedPtr()](float) mutable -> bool
					{
						bool bContinue = This->OnTick();
						if (!bContinue) This.Reset();
						return bContinue;
					}));
			return Result;
		}

		// Returns true to keep ticking, false when done.
		bool OnTick()
		{
			if (FPlatformTime::Seconds() - StartTime > 10.0)
			{
				Result->SetError(FString::Printf(TEXT("Timed out loading asset: %s"), *AssetPath));
				return false;
			}

			// Check to see if asset is loaded.
			TObjectPtr<UObject> Asset = FSoftObjectPath(AssetPath).ResolveObject();
			if (!Asset)
			{
				return true;
			}

			// Poll until asset-level and shader compilation are both complete.
			// This matches what the editor thumbnail system does before rendering.
			const IInterface_AsyncCompilation* AsyncComp =
				Cast<IInterface_AsyncCompilation>(Asset);
			if (AsyncComp && AsyncComp->IsCompiling())
			{
				return true;
			}

			// UMaterialInstance::IsCompiling() only checks the instance's own static
			// permutation resources; check the base material separately.
			if (UMaterialInterface* MatInterface = Cast<UMaterialInterface>(Asset))
			{
				if (MatInterface->IsCompiling())
				{
					return true;
				}
				if (UMaterial* Base = MatInterface->GetMaterial(); Base && Base->IsCompiling())
				{
					return true;
				}
			}
			// Poll for texture async build and mip streaming completion.
			if (UTexture* Texture = Cast<UTexture>(Asset))
			{
				if (!Texture->IsAsyncCacheComplete() || Texture->HasPendingInitOrStreaming())
				{
					return true;
				}
			}

			// All compilation and streaming done. Release the streamable handle and render.
			StreamableHandle.Reset();
			TickerHandle.Reset();
			FlushRenderingCommands();

			FObjectThumbnail NewThumbnail;
			ThumbnailTools::RenderThumbnail(
				Asset,
				ThumbnailTools::DefaultThumbnailSize,
				ThumbnailTools::DefaultThumbnailSize,
				ThumbnailTools::EThumbnailTextureFlushMode::NeverFlush,
				nullptr,
				&NewThumbnail);

			// CaptureAssetImage wants an image with no translucency, which thumbnails can have
			constexpr bool bForceOpaque = true;
			TValueOrError<FToolsetImage, FString> Converted =
				ToolsetImageFromObjectThumbnail(NewThumbnail, bForceOpaque);
			if (Converted.HasValue())
			{
				Result->SetValue(Converted.GetValue());
			}
			else
			{
				Result->SetError(FString::Printf(
					TEXT("Failed to render thumbnail for %s: %s"),
					*Asset->GetPathName(), *Converted.GetError()));
			}
			return false;
		}

		FString AssetPath;
		TStrongObjectPtr<UToolCallAsyncResultImage> Result;
		TSharedPtr<FStreamableHandle> StreamableHandle;
		FTSTicker::FDelegateHandle TickerHandle;
		double StartTime;
	};

	// Reads cached asset thumbnails on the game thread, then PNG-compresses them on background tasks,
	// completing an async array result once every task finishes. Mirrors FAssetThumbnailCapture's
	// ticker-driven lifetime.
	class FAssetThumbnailBatch : public TSharedFromThis<FAssetThumbnailBatch>
	{
	public:
		FAssetThumbnailBatch() :
			Result(NewObject<UToolCallAsyncResultImageArray>())
		{
		}

		static TStrongObjectPtr<UToolCallAsyncResultImageArray> Start(const TArray<FString>& InAssetPaths)
		{
			return MakeShared<FAssetThumbnailBatch>()->StartBatch(InAssetPaths);
		}

	private:
		// One unit of compression work: which output slot it fills and the raw thumbnail to encode.
		struct FEncodeJob
		{
			int32 Index;
			FObjectThumbnail Thumbnail;
		};

		TStrongObjectPtr<UToolCallAsyncResultImageArray> StartBatch(const TArray<FString>& AssetPaths)
		{
			const IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

			// A missing asset is the most likely failure and costs almost nothing to detect, so fail
			// the whole call up front — before any compression work — rather than returning a partial
			// result.
			TArray<FAssetData> AssetDatas;
			AssetDatas.Reserve(AssetPaths.Num());
			TArray<FString> NotFound;
			for (const FString& AssetPath : AssetPaths)
			{
				const FString ObjectPath = NormalizeAssetPath(AssetPath).ToString();
				FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
				if (!AssetData.IsValid())
				{
					NotFound.Add(AssetPath);
				}
				AssetDatas.Add(MoveTemp(AssetData));
			}
			if (NotFound.Num() > 0)
			{
				Result->SetError(FString::Printf(
					TEXT("GetAssetThumbnails: %d of %d asset(s) not found: %s"),
					NotFound.Num(), AssetPaths.Num(), *FString::Join(NotFound, TEXT(", "))));
				return Result;
			}

			Images.SetNum(AssetPaths.Num());

			// Asset registry and package access are game-thread-only, so read the cached thumbnails
			// here. An asset with no saved thumbnail keeps its empty slot — not a failure.
			for (int32 Index = 0; Index < AssetDatas.Num(); ++Index)
			{
				FObjectThumbnail Cached;
				if (ThumbnailTools::LoadThumbnailFromPackage(AssetDatas[Index], Cached))
				{
					EncodeJobs.Add(FEncodeJob{ Index, MoveTemp(Cached) });
				}
			}

			// Empty request, or no asset had a saved thumbnail — nothing to compress.
			if (EncodeJobs.Num() == 0)
			{
				Result->SetValue(MoveTemp(Images));
				return Result;
			}

			// Load the image codec on the game thread so the worker tasks can fetch the already-loaded
			// module safely — modules may only be *loaded* from the game thread.
			FModuleManager::Get().LoadModule(TEXT("ImageWrapper"));

			// PNG-compressing a thumbnail is ~7ms, so compress them on background tasks rather than
			// blocking the game thread. One task per thumbnail benchmarked fastest: the scheduler's
			// per-task cost is negligible next to the compress, and finer granularity keeps more
			// workers busy.
			NumTasks = EncodeJobs.Num();
			for (int32 JobIndex = 0; JobIndex < NumTasks; ++JobIndex)
			{
				// Launch and forget — the scheduler owns the task; completion is tracked via
				// CompletedTasks instead of retained handles (which would be O(N) memory). Capturing
				// JobIndex by value is safe because EncodeJobs and Images are never resized after
				// launch and each task writes only its own slot, so no locking is needed.
				UE::Tasks::Launch(TEXT("GetAssetThumbnails.Encode"),
					[this, JobIndex]
					{
						const FEncodeJob& Job = EncodeJobs[JobIndex];
						// Don't convert thumbnail opacity for general usage.
						constexpr bool bForceOpaque = false;
						TValueOrError<FToolsetImage, FString> Converted =
							ToolsetImageFromObjectThumbnail(Job.Thumbnail, bForceOpaque);
						if (Converted.HasValue())
						{
							Images[Job.Index] = Converted.StealValue();
						}
						// A thumbnail that fails to decode keeps its empty slot — not a failure.
						CompletedTasks.fetch_add(1, std::memory_order_acq_rel);
					});
			}

			// The ticker keeps this batch — and the buffers the tasks write into — alive until every
			// compression task has finished.
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda(
					[This = AsShared().ToSharedPtr()](float) mutable -> bool
					{
						bool bContinue = This->OnTick();
						if (!bContinue) This.Reset();
						return bContinue;
					}));
			return Result;
		}

		// Returns true to keep ticking, false once every compression task has completed. Counting
		// completions rather than scanning task handles keeps the per-tick cost O(1).
		bool OnTick()
		{
			if (CompletedTasks.load(std::memory_order_acquire) < NumTasks)
			{
				return true;
			}
			TickerHandle.Reset();
			Result->SetValue(MoveTemp(Images));
			return false;
		}

		TStrongObjectPtr<UToolCallAsyncResultImageArray> Result;
		TArray<FEncodeJob> EncodeJobs;
		TArray<FToolsetImage> Images;
		FTSTicker::FDelegateHandle TickerHandle;
		// acq_rel increments chain each task's image writes into the count, so when OnTick's
		// acquire-load sees CompletedTasks == NumTasks, every image write is visible to it.
		std::atomic<int32> CompletedTasks{ 0 };
		int32 NumTasks = 0;
	};
}


UToolCallAsyncResultImage* UEditorAppToolset::CaptureAssetImage(const FString& AssetPath)
{
	TObjectPtr<UToolCallAsyncResultImage> Result = NewObject<UToolCallAsyncResultImage>();
	const FString ObjectPath = NormalizeAssetPath(AssetPath).ToString();
	const FAssetData AssetData =
		IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
	if (!AssetData.IsValid())
	{
		Result->SetError(FString::Printf(TEXT("Asset not found: %s"), *ObjectPath));
		return Result.Get();
	}
	else if (AssetData.IsInstanceOf<UWorld>())
	{
		Result->SetError(FString::Printf(
			TEXT("CaptureAssetImage does not support levels; use CaptureViewport for the current level: %s"),
			*ObjectPath));
	}
	else if (!AssetData.IsInstanceOf<UAnimationAsset>() &&
		!AssetData.IsInstanceOf<USkeleton>() &&
		!AssetData.IsInstanceOf<UStaticMesh>() &&
		!AssetData.IsInstanceOf<USkeletalMesh>() &&
		!AssetData.IsInstanceOf<UTexture>() &&
		!AssetData.IsInstanceOf<UMaterialInterface>())
	{
		Result->SetError(FString::Printf(
			TEXT("Asset type does not support image capture: %s"), *ObjectPath));
	}
	else
	{
		Result = FAssetThumbnailCapture::Start(ObjectPath).Get();
	}
	return Result.Get();
}

UToolCallAsyncResultImageArray* UEditorAppToolset::GetAssetThumbnails(const TArray<FString>& AssetPaths)
{
	return FAssetThumbnailBatch::Start(AssetPaths).Get();
}

TArray<AActor*> UEditorAppToolset::GetSelectedActors()
{
	TArray<AActor*> Result;
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return Result;
	}
	for (FSelectionIterator Iter(*GEditor->GetSelectedActors()); Iter; ++Iter)
	{
		if (AActor* Actor = Cast<AActor>(*Iter))
		{
			Result.Add(Actor);
		}
	}
	return Result;
}

FAssetEditorSelection UEditorAppToolset::GetAssetEditorSelection(UObject* Asset)
{
	FAssetEditorSelection Result;
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Asset is null."));
		return Result;
	}
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return Result;
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditorSubsystem)
	{
		return Result;
	}

	// Null when the asset is not open in an editor, so there is no editor selection to report.
	IAssetEditorInstance* Editor = AssetEditorSubsystem->FindEditorForAsset(Asset, /*bFocusIfOpen=*/false);
	if (!Editor)
	{
		return Result;
	}

	// Graph and widget selection per editor type. Blueprint, Widget, and Material editors derive from
	// FAssetEditorToolkit, so these downcasts from IAssetEditorInstance are valid. Toolkit is set only
	// in these branches; it stays null for editor instances that are not FAssetEditorToolkit (e.g.
	// UAssetEditor-based editors), guarding the details-panel cast below.
	FGraphPanelSelectionSet SelectedNodes;
	FAssetEditorToolkit* Toolkit = nullptr;
	if (Cast<UWidgetBlueprint>(Asset))
	{
		FWidgetBlueprintEditor* WidgetEditor = static_cast<FWidgetBlueprintEditor*>(Editor);
		Toolkit = WidgetEditor;
		Result.FocusedGraph = WidgetEditor->GetFocusedGraph();
		SelectedNodes = WidgetEditor->GetSelectedNodes();
		for (const FWidgetReference& Ref : WidgetEditor->GetSelectedWidgets())
		{
			if (Ref.IsValid())
			{
				if (UWidget* Template = Ref.GetTemplate())
				{
					Result.SelectedObjects.Add(Template);
				}
			}
		}
	}
	else if (Asset->IsA<UBlueprint>())
	{
		FBlueprintEditor* BlueprintEditor = static_cast<FBlueprintEditor*>(Editor);
		Toolkit = BlueprintEditor;
		Result.FocusedGraph = BlueprintEditor->GetFocusedGraph();
		SelectedNodes = BlueprintEditor->GetSelectedNodes();
	}
	else if (UMaterial* Material = Cast<UMaterial>(Asset))
	{
		IMaterialEditor* MaterialEditor = static_cast<IMaterialEditor*>(Editor);
		Toolkit = MaterialEditor;
		Result.FocusedGraph = Material->MaterialGraph.Get();
		SelectedNodes = MaterialEditor->GetSelectedNodes();
	}
	for (UObject* Node : SelectedNodes)
	{
		if (UEdGraphNode* GraphNode = Cast<UEdGraphNode>(Node))
		{
			Result.SelectedObjects.Add(GraphNode);
		}
	}

	// Objects shown in the editor's details panels (captures selections the graph query misses, e.g.
	// components picked in a Blueprint's components panel).
	if (Toolkit)
	{
		TArray<TSharedRef<SWidget>> DetailsViewWidgets;
		FindDescendantWidgetsOfType(DetailsViewWidgets, Toolkit->GetToolkitHost()->GetParentWidget(), TEXT("SDetailsView"));
		for (const TSharedRef<SWidget>& DetailsWidget : DetailsViewWidgets)
		{
			TSharedRef<IDetailsView> DetailsView = StaticCastSharedRef<IDetailsView>(DetailsWidget);
			for (const TWeakObjectPtr<UObject>& WeakObj : DetailsView->GetSelectedObjects())
			{
				if (UObject* Obj = WeakObj.Get())
				{
					Result.SelectedObjects.AddUnique(Obj);
				}
			}
		}
	}

	return Result;
}

void UEditorAppToolset::SelectAssetEditorObjects(UObject* Asset, const TArray<UObject*>& Objects)
{
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Asset is null."));
		return;
	}
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditorSubsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Asset editor subsystem not found."));
		return;
	}

	IAssetEditorInstance* Editor = AssetEditorSubsystem->FindEditorForAsset(Asset, /*bFocusIfOpen=*/false);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Asset is not open in an editor."));
		return;
	}

	// Blueprint and Widget editors derive from FBlueprintEditor. The downcasts from IAssetEditorInstance
	// are valid because both derive from FAssetEditorToolkit (see GetAssetEditorSelection).
	FBlueprintEditor* BlueprintEditor = nullptr;
	FWidgetBlueprintEditor* WidgetEditor = nullptr;
	if (Cast<UWidgetBlueprint>(Asset))
	{
		WidgetEditor = static_cast<FWidgetBlueprintEditor*>(Editor);
		BlueprintEditor = WidgetEditor;
	}
	else if (Asset->IsA<UBlueprint>())
	{
		BlueprintEditor = static_cast<FBlueprintEditor*>(Editor);
	}
	else if (Cast<UMaterial>(Asset))
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Setting selection is not supported for material editors."));
		return;
	}
	else
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Setting selection is not supported for this asset editor."));
		return;
	}

	// Objects are validated and partitioned before anything is applied, so a bad object leaves the
	// existing selection untouched rather than half-replaced.
	TSet<FWidgetReference> WidgetRefs;
	TArray<UEdGraphNode*> GraphNodes;
	for (UObject* Object : Objects)
	{
		if (UWidget* Widget = Cast<UWidget>(Object); Widget && WidgetEditor)
		{
			WidgetRefs.Add(WidgetEditor->GetReferenceFromTemplate(Widget));
		}
		else if (UEdGraphNode* Node = Cast<UEdGraphNode>(Object))
		{
			if (!BlueprintEditor->IsGraphInCurrentBlueprint(Node->GetGraph()))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("Node '%s' is not in the blueprint open in this editor."), *Node->GetName()));
				return;
			}
			GraphNodes.Add(Node);
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Cannot select '%s' in a %s editor; expected %s."),
				Object ? *Object->GetName() : TEXT("null"),
				WidgetEditor ? TEXT("widget") : TEXT("blueprint"),
				WidgetEditor ? TEXT("a widget or graph node") : TEXT("a graph node")));
			return;
		}
	}

	// Opened before the selection changes: opening a graph can leave Designer mode, and a failure must
	// not disturb the existing selection.
	TMap<UEdGraph*, TSharedRef<SGraphEditor>> GraphEditors;
	for (UEdGraphNode* Node : GraphNodes)
	{
		UEdGraph* Graph = Node->GetGraph();
		if (GraphEditors.Contains(Graph))
		{
			continue;
		}
		TSharedPtr<SGraphEditor> GraphEditor = BlueprintEditor->OpenGraphAndBringToFront(Graph, /*bSetFocus=*/false);
		if (!GraphEditor.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Could not open a graph editor for graph '%s'."), *Graph->GetName()));
			return;
		}
		GraphEditors.Add(Graph, GraphEditor.ToSharedRef());
	}

	if (WidgetEditor)
	{
		WidgetEditor->SelectWidgets(WidgetRefs, /*bAppendOrToggle=*/false);
	}
	BlueprintEditor->ClearSelectionStateFor(FBlueprintEditor::SelectionState_Graph);
	for (UEdGraphNode* Node : GraphNodes)
	{
		GraphEditors.FindChecked(Node->GetGraph())->SetNodeSelection(Node, /*bSelect=*/true);
	}
}

TArray<FString> UEditorAppToolset::GetSelectedOutlinerFolders()
{
	TArray<FString> Result;
	FLevelEditorModule* LevelEditorModule =
		FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	if (!LevelEditorModule)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("LevelEditor module is not loaded."));
		return Result;
	}
	TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule->GetFirstLevelEditor();
	if (!LevelEditor.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No level editor is open."));
		return Result;
	}

	// Up to four outliners can be docked side-by-side and simultaneously visible;
	// union across all of them so the agent doesn't quietly drop selections in
	// secondary outliners the user can see.
	for (const TWeakPtr<ISceneOutliner>& WeakOutliner : LevelEditor->GetAllSceneOutliners())
	{
		TSharedPtr<ISceneOutliner> Outliner = WeakOutliner.Pin();
		if (!Outliner.IsValid())
		{
			continue;
		}
		FSceneOutlinerItemSelection Selection(Outliner->GetTree().GetSelectedItems());
		TArray<FFolderTreeItem*> FolderItems;
		Selection.Get<FFolderTreeItem>(FolderItems);
		for (const FFolderTreeItem* FolderItem : FolderItems)
		{
			if (FolderItem)
			{
				Result.AddUnique(FolderItem->GetPath().ToString());
			}
		}
	}
	return Result;
}

void UEditorAppToolset::SelectOutlinerFolders(const TArray<FString>& FolderPaths)
{
	FLevelEditorModule* LevelEditorModule =
		FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	if (!LevelEditorModule)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("LevelEditor module is not loaded."));
		return;
	}
	TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule->GetFirstLevelEditor();
	if (!LevelEditor.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No level editor is open."));
		return;
	}

	TSet<FName> RequestedPaths;
	RequestedPaths.Reserve(FolderPaths.Num());
	for (const FString& Path : FolderPaths)
	{
		RequestedPaths.Add(FName(*Path));
	}

	TSet<FName> MatchedPaths;
	for (const TWeakPtr<ISceneOutliner>& WeakOutliner : LevelEditor->GetAllSceneOutliners())
	{
		TSharedPtr<ISceneOutliner> Outliner = WeakOutliner.Pin();
		if (!Outliner.IsValid())
		{
			continue;
		}

		// Snapshot non-folder selections so we don't clobber actor selection as
		// a side effect of replacing the outliner's tree selection.
		TSet<FSceneOutlinerTreeItemID> PreservedIDs;
		for (const FSceneOutlinerTreeItemPtr& Item : Outliner->GetTree().GetSelectedItems())
		{
			if (Item.IsValid() && !Item->IsA<FFolderTreeItem>())
			{
				PreservedIDs.Add(Item->GetID());
			}
		}

		Outliner->SetSelection([&RequestedPaths, &MatchedPaths, &PreservedIDs](ISceneOutlinerTreeItem& Item)
		{
			if (FFolderTreeItem* Folder = Item.CastTo<FFolderTreeItem>())
			{
				const FName Path = Folder->GetPath();
				if (RequestedPaths.Contains(Path))
				{
					MatchedPaths.Add(Path);
					return true;
				}
				return false;
			}
			return PreservedIDs.Contains(Item.GetID());
		});
	}

	TArray<FString> NotFound;
	for (const FName& Requested : RequestedPaths)
	{
		if (!MatchedPaths.Contains(Requested))
		{
			NotFound.Add(Requested.ToString());
		}
	}
	if (!NotFound.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Folder(s) not found in any outliner: %s"),
			*FString::Join(NotFound, TEXT(", "))));
	}
}

void UEditorAppToolset::SelectActors(const TArray<AActor*>& Actors)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}
	USelection* Selection = GEditor->GetSelectedActors();
	Selection->Modify();
	Selection->BeginBatchSelectOperation();
	GEditor->SelectNone(false, true, false);
	for (AActor* Actor : Actors)
	{
		if (Actor)
		{
			GEditor->SelectActor(Actor, true, false);
		}
	}
	Selection->EndBatchSelectOperation();
	GEditor->NoteSelectionChange();
}

FTransform UEditorAppToolset::GetCameraTransform()
{
	if (!GCurrentLevelEditingViewportClient)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no current level camera."));
		return FTransform::Identity;
	}
	return FTransform(
		GCurrentLevelEditingViewportClient->GetViewRotation(),
		GCurrentLevelEditingViewportClient->GetViewLocation());
}

void UEditorAppToolset::SetCameraTransform(const FTransform& Transform)
{
	if (!GCurrentLevelEditingViewportClient)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no current level camera."));
		return;
	}
	// TransitionToLocation with bInstant=true sets the position AND cancels any
	// in-flight camera lerp (e.g. from a recent FocusOnActors call) — without this,
	// the next tick's UpdateTransition would keep moving the camera toward the
	// previous focus target.
	GCurrentLevelEditingViewportClient->GetViewTransform().TransitionToLocation(
		Transform.GetLocation(), nullptr, /*bInstant=*/true);
	GCurrentLevelEditingViewportClient->SetViewRotation(Transform.Rotator());
}

void UEditorAppToolset::FocusOnActors(const TArray<AActor*>& Actors)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}
	if (GEditor->PlayWorld)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FocusOnActors is not supported during PIE."));
		return;
	}

	GEditor->MoveViewportCamerasToActor(Actors, true);
}

FVector UEditorAppToolset::GetPivotLocation()
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return FVector::ZeroVector;
	}
	return GEditor->GetPivotLocation();
}

void UEditorAppToolset::SetPivotLocation(const FVector& Location, bool bSnapToGrid)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}
	GEditor->SetPivot(Location, bSnapToGrid, /*bIgnoreAxis=*/true, /*bAssignPivot=*/false);
}

TArray<AActor*> UEditorAppToolset::GetVisibleActors()
{
	TArray<AActor*> Result;
	if (!GEditor || !GCurrentLevelEditingViewportClient || !GCurrentLevelEditingViewportClient->Viewport)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return Result;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No world to query."));
		return Result;
	}
	FLevelEditorViewportClient* LevelVC = GCurrentLevelEditingViewportClient;
	FSceneViewFamily ViewFamily(FSceneViewFamily::ConstructionValues(
		LevelVC->Viewport, LevelVC->GetScene(), LevelVC->EngineShowFlags)
		.SetRealtimeUpdate(LevelVC->IsRealtime()));
	const TSharedPtr<FSceneView> SceneView = MakeShareable<>(LevelVC->CalcSceneView(&ViewFamily));
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const FBox Box = It->GetComponentsBoundingBox(/*bNonColliding=*/true);
		const bool bInFrustum = Box.IsValid
			? SceneView->ViewFrustum.IntersectBox(Box.GetCenter(), Box.GetExtent())
			: SceneView->ViewFrustum.IntersectSphere(It->GetActorLocation(), 0.f);
		if (bInFrustum)
		{
			Result.Add(*It);
		}
	}
	return Result;
}

FVector2D UEditorAppToolset::WorldPosToScreenCoords(FVector Position)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return FVector2D::ZeroVector;
	}
	UUnrealEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>();
	check(Subsystem);
	FVector2D ScreenCoords;
	if (!Subsystem->WorldToScreen(Position, ScreenCoords))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Unable to convert position into screen space."));
		return FVector2D::ZeroVector;
	}
	FIntPoint Size;
	if (!Subsystem->GetLevelViewportSize(Size))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Unable to retrieve viewport size."));
		return FVector2D::ZeroVector;
	}
	return FVector2D(ScreenCoords.X / Size.X, ScreenCoords.Y / Size.Y);
}

FVector UEditorAppToolset::ScreenCoordsToWorld(FVector2D Coords, float TraceDistance)
{
	if (Coords.X < 0 || Coords.X > 1 || Coords.Y < 0 || Coords.Y > 1)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Invalid viewport coords (%f, %f)."), Coords.X, Coords.Y));
		return FVector::ZeroVector;
	}
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return FVector::ZeroVector;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No world to query."));
		return FVector::ZeroVector;
	}
	UUnrealEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>();
	check(Subsystem);
	FIntPoint Size;
	if (!Subsystem->GetLevelViewportSize(Size))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Unable to retrieve viewport size."));
		return FVector::ZeroVector;
	}
	FVector Origin, Direction;
	const FVector2D PixelCoords(Coords.X * Size.X, Coords.Y * Size.Y);
	if (!Subsystem->ScreenToWorld(PixelCoords, Origin, Direction))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Unable to convert screen coordinates into world space."));
		return FVector::ZeroVector;
	}
	FHitResult HitResult;
	TArray<AActor*> ActorsToIgnore;
	const bool bHit = UKismetSystemLibrary::LineTraceSingle(
		World,
		Origin,
		Origin + Direction * TraceDistance,
		ETraceTypeQuery::TraceTypeQuery1,
		true,
		ActorsToIgnore,
		EDrawDebugTrace::None,
		HitResult,
		true);
	if (!bHit)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Unable to find a solid surface at the given screen coordinates."));
		return FVector::ZeroVector;
	}
	return HitResult.Location;
}

TArray<FString> UEditorAppToolset::GetSelectedAssets()
{
	FContentBrowserModule& ContentBrowserModule =
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	TArray<FAssetData> AssetData;
	ContentBrowserModule.Get().GetAllSelectedAssets(AssetData);
	TArray<FString> Result;
	for (const FAssetData& Data : AssetData)
	{
		Result.Add(Data.GetSoftObjectPath().ToString());
	}
	return Result;
}

UAsyncFunctionResultVoid* UEditorAppToolset::SelectAssets(const TArray<FString>& AssetPaths)
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TSet<FName> ExpectedPackages;
	for (const FString& Path : AssetPaths)
	{
		// Accept either /Pkg.Asset (canonical) or bare /Pkg form; ObjectPathToPackageName
		// returns the input unchanged when no '.' separator is present.
		const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
		TArray<FAssetData> Found;
		AssetRegistry.GetAssetsByPackageName(FName(*PackageName), Found);
		if (Found.Num() > 0)
		{
			ExpectedPackages.Add(Found[0].PackageName);
		}
	}

	UEditorAssetLibrary::SyncBrowserToObjects(AssetPaths);

	// Selection is applied asynchronously by the content browser. Poll each tick
	// until all expected assets appear in the selection or the timeout elapses.
	TStrongObjectPtr<UAsyncFunctionResultVoid> StrongResult(Result);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[StrongResult, ExpectedPackages, StartTime = FPlatformTime::Seconds()](float) mutable -> bool
		{
			FContentBrowserModule& CBModule =
				FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
			TArray<FAssetData> SelectedAssets;
			CBModule.Get().GetAllSelectedAssets(SelectedAssets);
			TSet<FName> SelectedPackages;
			for (const FAssetData& Data : SelectedAssets)
			{
				SelectedPackages.Add(Data.PackageName);
			}
			bool bAllSelected = true;
			for (const FName& Expected : ExpectedPackages)
			{
				if (!SelectedPackages.Contains(Expected))
				{
					bAllSelected = false;
					break;
				}
			}
			if (bAllSelected)
			{
				StrongResult->SetCompleted();
				StrongResult.Reset();
				return false;
			}
			const float MaxSelectionTime = 5.f;
			if (FPlatformTime::Seconds() - StartTime > MaxSelectionTime)
			{
				StrongResult->SetError(TEXT("Timed out waiting for asset selection."));
				StrongResult.Reset();
				return false;
			}
			return true; // keep polling
		}));

	return Result;
}

FString UEditorAppToolset::GetContentBrowserPath()
{
	FContentBrowserModule& ContentBrowserModule =
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	const FContentBrowserItemPath CurrentPath = ContentBrowserModule.Get().GetCurrentPath();
	return CurrentPath.HasInternalPath() ? CurrentPath.GetInternalPathString() : FString();
}

void UEditorAppToolset::SetContentBrowserPath(const FString& Path)
{
	FContentBrowserModule& ContentBrowserModule =
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	ContentBrowserModule.Get().SetSelectedPaths({Path});
	const FString ResultPath = UEditorAppToolset::GetContentBrowserPath();
	if (ResultPath != Path)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to navigate content browser to '%s': ended up at '%s'."),
			*Path, *ResultPath));
	}
}

void UEditorAppToolset::OpenEditorForAsset(const FString& AssetPath)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}
	const FString ObjectPath = NormalizeAssetPath(AssetPath).ToString();
	UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath);
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("%s is not a valid asset path."), *AssetPath));
		return;
	}
	// Opening a World reloads the level from disk via a full MAP LOAD. When it is already the
	// current editor world, that reload silently discards unsaved changes and can fatally fail the
	// map-load GC leak check if anything still references the outgoing world, so treat it as a no-op.
	// This guard lives here rather than in UAssetEditorSubsystem::OpenEditorForAsset on purpose: that
	// method also backs Content Browser activation, whose reload-on-double-click of the open world is
	// intended behavior. Guarding the subsystem regressed that path, so keep the no-op local to this tool.
	if (const UWorld* World = Cast<UWorld>(Asset); World && World == GEditor->GetEditorWorldContext().World())
	{
		return;
	}
	UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	check(Subsystem);
	if (!Subsystem->OpenEditorForAsset(Asset))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to open editor for asset: %s"), *AssetPath));
	}
}

int32 UEditorAppToolset::CloseEditorForAsset(
	const FString& AssetPath, const EEditorCloseUnsavedChanges UnsavedChanges)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return 0;
	}
	const FString ObjectPath = NormalizeAssetPath(AssetPath).ToString();
	UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath);
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("%s is not a valid asset path."), *AssetPath));
		return 0;
	}
	UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	check(Subsystem);
	if (Subsystem->FindEditorsForAssetAndSubObjects(Asset).IsEmpty())
	{
		return 0;
	}

	// Resolve unsaved changes before closing so a failure leaves the editor open.
	if (Asset->GetPackage()->IsDirty())
	{
		switch (UnsavedChanges)
		{
		case EEditorCloseUnsavedChanges::Fail:
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s has unsaved changes. Choose Save or Discard to close its editor."), *AssetPath));
			return 0;
		case EEditorCloseUnsavedChanges::Save:
			if (!UEditorAssetLibrary::SaveLoadedAsset(Asset, /*bOnlyIfIsDirty=*/ true))
			{
				UKismetSystemLibrary::RaiseScriptError(
					FString::Printf(TEXT("Failed to save %s, so its editor was not closed."), *AssetPath));
				return 0;
			}
			break;
		case EEditorCloseUnsavedChanges::Discard:
			break;
		}
	}

	return Subsystem->CloseAllEditorsForAsset(Asset);
}

TArray<FString> UEditorAppToolset::GetOpenAssets()
{
	TArray<FString> Result;
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return Result;
	}
	UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	check(Subsystem);
	for (UObject* Asset : Subsystem->GetAllEditedAssets())
	{
		if (Asset)
		{
			Result.Add(Asset->GetPathName());
		}
	}
	return Result;
}

namespace
{
	// Returns nullptr (and raises a script error) if the CollectionManager module isn't loaded.
	ICollectionContainer* GetProjectCollectionContainer()
	{
		if (!FCollectionManagerModule::IsModuleAvailable())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("CollectionManager module is not loaded."));
			return nullptr;
		}
		return &FCollectionManagerModule::GetModule().Get().GetProjectCollectionContainer().Get();
	}

	ECollectionShareType::Type ToEngineShareType(ECollectionScriptingShareType InShare)
	{
		switch (InShare)
		{
		case ECollectionScriptingShareType::Local:   return ECollectionShareType::CST_Local;
		case ECollectionScriptingShareType::Private: return ECollectionShareType::CST_Private;
		case ECollectionScriptingShareType::Shared:  return ECollectionShareType::CST_Shared;
		}
		checkNoEntry();
		return ECollectionShareType::CST_Local;
	}

	// System collections are engine-managed and not part of the scripting enum; callers should
	// filter them out before calling this.
	ECollectionScriptingShareType FromEngineShareType(ECollectionShareType::Type InType)
	{
		switch (InType)
		{
		case ECollectionShareType::CST_Local:   return ECollectionScriptingShareType::Local;
		case ECollectionShareType::CST_Private: return ECollectionScriptingShareType::Private;
		case ECollectionShareType::CST_Shared:  return ECollectionScriptingShareType::Shared;
		default: break;
		}
		checkNoEntry();
		return ECollectionScriptingShareType::Local;
	}

}

TArray<FContentBrowserCollectionInfo> UEditorAppToolset::ListCollections()
{
	TArray<FContentBrowserCollectionInfo> Result;
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container)
	{
		return Result;
	}

	TArray<FCollectionNameType> Collections;
	Container->GetCollections(Collections);
	Result.Reserve(Collections.Num());
	for (const FCollectionNameType& Collection : Collections)
	{
		// System collections are engine-managed and not representable in
		// ECollectionScriptingShareType; skip them.
		if (Collection.Type == ECollectionShareType::CST_System)
		{
			continue;
		}

		FContentBrowserCollectionInfo Info;
		Info.Name = Collection.Name.ToString();
		Info.ShareType = FromEngineShareType(Collection.Type);
		Result.Add(MoveTemp(Info));
	}
	return Result;
}

TArray<FString> UEditorAppToolset::GetCollectionAssets(const FContentBrowserCollectionInfo& Collection)
{
	TArray<FString> Result;
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container)
	{
		return Result;
	}

	const ECollectionShareType::Type EngineShareType = ToEngineShareType(Collection.ShareType);
	const FName Name(*Collection.Name);
	if (!Container->CollectionExists(Name, EngineShareType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Collection not found: '%s' (%s)"), *Collection.Name,
			ECollectionShareType::ToString(EngineShareType)));
		return Result;
	}
	TArray<FSoftObjectPath> AssetPaths;
	Container->GetAssetsInCollection(Name, EngineShareType, AssetPaths);
	Result.Reserve(AssetPaths.Num());
	for (const FSoftObjectPath& Path : AssetPaths)
	{
		Result.Add(Path.ToString());
	}
	return Result;
}

void UEditorAppToolset::CreateCollection(const FString& CollectionName, ECollectionScriptingShareType ShareType)
{
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container) return;

	FText Error;
	if (!Container->CreateCollection(FName(*CollectionName), ToEngineShareType(ShareType),
		ECollectionStorageMode::Static, &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error.ToString());
	}
}

void UEditorAppToolset::DestroyCollection(const FContentBrowserCollectionInfo& Collection)
{
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container) return;

	FText Error;
	if (!Container->DestroyCollection(FName(*Collection.Name), ToEngineShareType(Collection.ShareType), &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error.ToString());
	}
}

void UEditorAppToolset::AddAssetsToCollection(const FContentBrowserCollectionInfo& Collection, const TArray<FString>& AssetPaths)
{
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container) return;

	const ECollectionShareType::Type EngineShareType = ToEngineShareType(Collection.ShareType);
	const FName Name(*Collection.Name);
	if (!Container->CollectionExists(Name, EngineShareType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Collection not found: '%s' (%s)"), *Collection.Name,
			ECollectionShareType::ToString(EngineShareType)));
		return;
	}

	// Filter to items not already in the collection: the engine treats "all items
	// already present" as a failure, but for the agent that's the desired-state-met
	// case and should be a no-op.
	TArray<FSoftObjectPath> ToAdd;
	ToAdd.Reserve(AssetPaths.Num());
	for (const FString& Path : AssetPaths)
	{
		FSoftObjectPath Obj = NormalizeAssetPath(Path);
		if (!Container->IsObjectInCollection(Obj, Name, EngineShareType))
		{
			ToAdd.Add(MoveTemp(Obj));
		}
	}
	if (ToAdd.IsEmpty()) return;

	FText Error;
	if (!Container->AddToCollection(Name, EngineShareType, ToAdd, /*OutNumAdded=*/nullptr, &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error.ToString());
	}
}

void UEditorAppToolset::RemoveAssetsFromCollection(const FContentBrowserCollectionInfo& Collection, const TArray<FString>& AssetPaths)
{
	ICollectionContainer* Container = GetProjectCollectionContainer();
	if (!Container) return;

	const ECollectionShareType::Type EngineShareType = ToEngineShareType(Collection.ShareType);
	const FName Name(*Collection.Name);
	if (!Container->CollectionExists(Name, EngineShareType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Collection not found: '%s' (%s)"), *Collection.Name,
			ECollectionShareType::ToString(EngineShareType)));
		return;
	}

	// Filter to items currently in the collection: removing items that aren't there
	// is the desired-state-met case and should be a no-op rather than an error.
	TArray<FSoftObjectPath> ToRemove;
	ToRemove.Reserve(AssetPaths.Num());
	for (const FString& Path : AssetPaths)
	{
		FSoftObjectPath Obj = NormalizeAssetPath(Path);
		if (Container->IsObjectInCollection(Obj, Name, EngineShareType))
		{
			ToRemove.Add(MoveTemp(Obj));
		}
	}
	if (ToRemove.IsEmpty()) return;

	FText Error;
	if (!Container->RemoveFromCollection(Name, EngineShareType, ToRemove, /*OutNumRemoved=*/nullptr, &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error.ToString());
	}
}

/**
 * Re-renders every visible editor viewport so a subsequent capture reflects current scene state.
 *
 * Slate's screenshot path redraws the window, but that only recomposites each viewport's existing
 * render target - the 3D scene itself is only re-rendered by UpdateSingleViewportClient. Without
 * this, a capture taken while the editor is backgrounded (or of a non-realtime viewport) returns
 * whatever was last drawn, which can be arbitrarily stale.
 */
static void RedrawVisibleEditorViewports()
{
	if (!GEditor)
	{
		return;
	}

	// GetAllViewportClients() returns a reference to the live array; UpdateSingleViewportClient can
	// tick level streaming and so mutate it, so iterate a copy.
	TArray<FEditorViewportClient*> ViewportClients = GEditor->GetAllViewportClients();
	for (FEditorViewportClient* ViewportClient : ViewportClients)
	{
		if (!ViewportClient || !ViewportClient->Viewport || !ViewportClient->IsVisible())
		{
			continue;
		}

		constexpr bool bForceChildViewportRedraw = false;
		constexpr bool bInvalidateHitProxies = false;
		ViewportClient->Invalidate(bForceChildViewportRedraw, bInvalidateHitProxies);

		constexpr bool bAllowNonRealtimeViewportToDraw = true;
		constexpr bool bLinkedOrthoMovement = false;
		GEditor->UpdateSingleViewportClient(ViewportClient, bAllowNonRealtimeViewportToDraw, bLinkedOrthoMovement);
	}

	// UpdateSingleViewportClient enqueues render commands; the screenshot reads back the render
	// target, so the scene draws must have landed before Slate's readback is issued.
	FlushRenderingCommands();
}

FToolsetImage UEditorAppToolset::CaptureEditorImage()
{
	RedrawVisibleEditorViewports();

	// Capture every visible Slate window (main window, asset editors, detached panels, etc.)
	// back-to-front, then composite them into a single image using their screen positions.
	struct FCapturedWindow
	{
		FSlateRect ScreenRect;
		TArray<FColor> Colors;
		FIntVector Size;
	};

	TArray<TSharedRef<SWindow>> Windows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);

	TArray<FCapturedWindow> Captured;
	float MinX = TNumericLimits<float>::Max();
	float MinY = TNumericLimits<float>::Max();
	float MaxX = TNumericLimits<float>::Lowest();
	float MaxY = TNumericLimits<float>::Lowest();

	for (const TSharedRef<SWindow>& Window : Windows)
	{
		FCapturedWindow& Entry = Captured.AddDefaulted_GetRef();
		Entry.ScreenRect = Window->GetRectInScreen();
		if (!FSlateApplication::Get().TakeScreenshot(Window, Entry.Colors, Entry.Size) ||
			Entry.Colors.IsEmpty())
		{
			Captured.Pop();
			continue;
		}
		MinX = FMath::Min(MinX, Entry.ScreenRect.Left);
		MinY = FMath::Min(MinY, Entry.ScreenRect.Top);
		MaxX = FMath::Max(MaxX, Entry.ScreenRect.Left + Entry.Size.X);
		MaxY = FMath::Max(MaxY, Entry.ScreenRect.Top + Entry.Size.Y);
	}

	if (Captured.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to capture any editor windows."));
		return FToolsetImage{};
	}

	const FIntPoint TotalSize(
		FMath::Max(1, FMath::RoundToInt(MaxX - MinX)),
		FMath::Max(1, FMath::RoundToInt(MaxY - MinY)));

	// Blit each window into the canvas at its screen-relative offset, back-to-front.
	TArray<FColor> Canvas;
	Canvas.SetNumZeroed(TotalSize.X * TotalSize.Y);
	for (const FCapturedWindow& Win : Captured)
	{
		const int32 OffsetX = FMath::RoundToInt(Win.ScreenRect.Left - MinX);
		const int32 OffsetY = FMath::RoundToInt(Win.ScreenRect.Top - MinY);
		for (int32 Row = 0; Row < Win.Size.Y; ++Row)
		{
			const int32 CanvasY = OffsetY + Row;
			if (CanvasY < 0 || CanvasY >= TotalSize.Y) continue;
			const int32 SrcX0 = FMath::Max(0, -OffsetX);
			const int32 SrcX1 = FMath::Min(Win.Size.X, TotalSize.X - OffsetX);
			if (SrcX0 >= SrcX1) continue;
			FMemory::Memcpy(
				&Canvas[CanvasY * TotalSize.X + OffsetX + SrcX0],
				&Win.Colors[Row * Win.Size.X + SrcX0],
				(SrcX1 - SrcX0) * sizeof(FColor));
		}
	}

	FIntPoint Dimensions = TotalSize;
	TArray<FColor> ScaledPixels;
	const int32 MaxImageSize = 1280;
	if (Dimensions.X > MaxImageSize || Dimensions.Y > MaxImageSize)
	{
		const float Scale = (Dimensions.X >= Dimensions.Y)
			? (float)MaxImageSize / Dimensions.X
			: (float)MaxImageSize / Dimensions.Y;
		const FIntPoint Scaled(
			FMath::Max(1, (int32)(Dimensions.X * Scale)),
			FMath::Max(1, (int32)(Dimensions.Y * Scale)));
		ScaledPixels.SetNumUninitialized(Scaled.X * Scaled.Y);
		for (int32 Y = 0; Y < Scaled.Y; ++Y)
		{
			for (int32 X = 0; X < Scaled.X; ++X)
			{
				ScaledPixels[Y * Scaled.X + X] =
					Canvas[(int32)(Y / Scale) * Dimensions.X + (int32)(X / Scale)];
			}
		}
		Dimensions = Scaled;
	}

	constexpr bool bForceOpaque = true;
	FToolsetImage Image;
	const TArray<FColor>& Final = ScaledPixels.Num() > 0 ? ScaledPixels : Canvas;
	if (!Image.SetFromImageView(FImageView(Final.GetData(), Dimensions.X, Dimensions.Y), bForceOpaque))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to encode editor screenshot."));
		return FToolsetImage{};
	}
	return Image;
}

UE::EditorToolset::EPIEStartupStatus UE::EditorToolset::FPIEStartupState::Tick(double Now, bool bHasSession, bool bHasWorld)
{
	// Phase changes must not extend the deadline.
	if (Now - RequestTime > TimeoutSeconds)
	{
		return EPIEStartupStatus::TimedOut;
	}

	// Queued requests may have no session or world yet.
	if (!bPostStarted)
	{
		return EPIEStartupStatus::Waiting;
	}

	// Require a live session through startup, login, and warmup.
	if (!bHasSession)
	{
		return EPIEStartupStatus::Ended;
	}

	// Local worlds normally exist here; online login can defer creation.
	if (!bHasWorld)
	{
		return EPIEStartupStatus::Waiting;
	}

	// Warmup excludes time spent waiting for a world.
	if (!WarmupStartTime.IsSet())
	{
		WarmupStartTime = Now;
	}

	return Now - WarmupStartTime.GetValue() < WarmupSeconds
		? EPIEStartupStatus::Waiting : EPIEStartupStatus::Ready;
}

namespace
{
	/**
	 * Completes StartPIE after startup and warmup. Local single-player worlds normally exist
	 * at OnPostStarted; deferred online login adds a wait for world creation.
	 * The core ticker works without a world and owns this watcher until completion.
	 * The watcher retains the result; its weak startup binding is removed on destruction.
	 */
	class FPIEStartupWatcher : public TSharedFromThis<FPIEStartupWatcher>
	{
	public:
		FPIEStartupWatcher(double RequestTime, double WarmupSeconds, double TimeoutSeconds)
			: StartupState(RequestTime, WarmupSeconds, TimeoutSeconds)
		{
		}

		static void Start(TNotNull<UAsyncFunctionResultVoid*> InResult, double InWarmupSeconds, double InTimeoutSeconds)
		{
			TSharedRef<FPIEStartupWatcher> Watcher = MakeShared<FPIEStartupWatcher>(FPlatformTime::Seconds(), InWarmupSeconds, InTimeoutSeconds);
			Watcher->Result = TStrongObjectPtr<UAsyncFunctionResultVoid>(InResult);

			// Subscribe before kicking the play request to avoid missing the event.
			Watcher->PIEStartedHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
				UE::Editor::PIE::OnPostStarted,
				UE::Editor::PIE::OnPostStarted.AddLambda(
					[WeakWatcher = Watcher->AsWeak()](const bool /*bIsSimulating*/) mutable
					{
						if (TSharedPtr<FPIEStartupWatcher> Pinned = WeakWatcher.Pin())
						{
							Pinned->StartupState.OnPostStarted();
						}
					}));

			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[This = Watcher.ToSharedPtr()](float) mutable -> bool
				{
					bool bContinue = This->OnTick();
					if (!bContinue)
					{
						This.Reset();
					}
					return bContinue;
				}));
		}

	private:
		// Completes the tool result; false releases ticker ownership.
		bool OnTick()
		{
			const UE::EditorToolset::EPIEStartupStatus Status = StartupState.Tick(
				FPlatformTime::Seconds(), GEditor && GEditor->IsPlayingSessionInEditor(), GEditor && GEditor->PlayWorld);
			switch (Status)
			{
			case UE::EditorToolset::EPIEStartupStatus::TimedOut:
				Result->SetError(TEXT("Timed out waiting for PIE to start."));
				return false;
			case UE::EditorToolset::EPIEStartupStatus::Ended:
				Result->SetError(TEXT("PIE ended before warmup completed."));
				return false;
			case UE::EditorToolset::EPIEStartupStatus::Ready:
				Result->SetCompleted();
				return false;
			case UE::EditorToolset::EPIEStartupStatus::Waiting:
				return true;
			}

			checkNoEntry();
			return true;
		}

	private:
		// Keeps the pending result alive through GC.
		TStrongObjectPtr<UAsyncFunctionResultVoid> Result;
		// Unsubscribes when the watcher is released.
		UE::ToolsetRegistry::FDelegateHandleRaii PIEStartedHandle;
		UE::EditorToolset::FPIEStartupState StartupState;
	};

	// Waits for ShutdownPIE to fire (PIE session has completely shutdown - the
	// symmetric counterpart to PostPIEStarted) and then completes the result.
	class FPIEShutdownWatcher : public TSharedFromThis<FPIEShutdownWatcher>
	{
	public:
		static void Start(TNotNull<UAsyncFunctionResultVoid*> InResult, double InTimeoutSeconds)
		{
			TSharedRef<FPIEShutdownWatcher> Watcher = MakeShared<FPIEShutdownWatcher>();
			Watcher->Result = TStrongObjectPtr<UAsyncFunctionResultVoid>(InResult);
			Watcher->TimeoutSeconds = InTimeoutSeconds;
			Watcher->RequestTime = FPlatformTime::Seconds();

			// Subscribe before kicking the end request to avoid missing the event.
			Watcher->ShutdownHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
				UE::Editor::PIE::OnShutdown,
				UE::Editor::PIE::OnShutdown.AddLambda(
					[WeakWatcher = Watcher->AsWeak()](const bool /*bIsSimulating*/) mutable
					{
						if (TSharedPtr<FPIEShutdownWatcher> Pinned = WeakWatcher.Pin())
						{
							Pinned->bShutdownFired = true;
						}
					}));

			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[This = Watcher.ToSharedPtr()](float) mutable -> bool
				{
					bool bContinue = This->OnTick();
					if (!bContinue)
					{
						This.Reset();
					}
					return bContinue;
				}));
		}

	private:
		// Returns true to keep ticking, false when done.
		bool OnTick()
		{
			if (bShutdownFired)
			{
				Result->SetCompleted();
				return false;
			}

			if (FPlatformTime::Seconds() - RequestTime > TimeoutSeconds)
			{
				Result->SetError(TEXT("Timed out waiting for PIE to stop."));
				return false;
			}

			// Stop requests need a world; retry if online login delayed its creation.
			if (GEditor && GEditor->PlayWorld)
			{
				GEditor->RequestEndPlayMap();
			}

			return true;
		}

	private:
		// The result object passed in externally. We hold a strong ref to it so it doesn't get GC'd.
		TStrongObjectPtr<UAsyncFunctionResultVoid> Result;
		UE::ToolsetRegistry::FDelegateHandleRaii ShutdownHandle;
		double RequestTime = 0.0;
		double TimeoutSeconds = 30.0;
		bool bShutdownFired = false;
	};

	// Shared setup for StartPIE. Assumes the caller has verified GEditor is valid
	// and no session is active. The watcher subscribes to UE::Editor::PIE::OnPostStarted,
	// which fires for in-process PIE only, so out-of-process editor play modes
	// are downgraded to in-viewport with a warning.
	void StartPlaySession(TNotNull<UAsyncFunctionResultVoid*> Result, const FPIESessionOptions& Options)
	{
		FPIEStartupWatcher::Start(Result, /*WarmupSeconds=*/FMath::Max(0.f, Options.WarmupSeconds), /*TimeoutSeconds=*/30.0);

		FRequestPlaySessionParams Params;
		Params.SessionDestination = EPlaySessionDestinationType::InProcess;
		Params.WorldType = Options.bSimulate
			? EPlaySessionWorldType::SimulateInEditor
			: EPlaySessionWorldType::PlayInEditor;

		// Caller-supplied transform overrides the GameMode's default spawn logic.
		if (Options.StartTransform.IsSet())
		{
			Params.StartLocation = Options.StartTransform->GetLocation();
			Params.StartRotation = Options.StartTransform->Rotator();
		}

		// Attach to the active level viewport so the session plays inside the editor
		// viewport instead of spawning a floating window. Mirrors the editor's own
		// Play button (FLevelEditorModule::StartPlayInEditorSession).
		TSharedPtr<IAssetViewport> ActiveLevelViewport;
		if (FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor")))
		{
			FLevelEditorModule& LevelEditorModule =
				FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
			ActiveLevelViewport = LevelEditorModule.GetFirstActiveViewport();
		}

		switch (Options.PlayMode.GetValue())
		{
		case PlayMode_InEditorFloating:
			// Caller asked for a floating window — leave DestinationSlateViewport unset.
			break;

		case PlayMode_InNewProcess:
		case PlayMode_InMobilePreview:
		case PlayMode_InVR:
		case PlayMode_QuickLaunch:
			UE_LOGF(LogEditorToolset, Warning, "Requested play mode is out-of-process and incompatible with "
				"this tool (the watcher needs in-process PIE). Falling back to Play In Viewport.");
			// fall through to attach to viewport
		default:
			if (ActiveLevelViewport.IsValid())
			{
				Params.DestinationSlateViewport = ActiveLevelViewport;
			}
			break;
		}

		GEditor->RequestPlaySession(Params);
	}
}

UAsyncFunctionResultVoid* UEditorAppToolset::StartPIE(const FPIESessionOptions& Options)
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (!GEditor)
	{
		Result->SetError(TEXT("Editor not found."));
		return Result;
	}
	// Reject duplicates during active and queued startup.
	if (GEditor->IsPlaySessionInProgress())
	{
		Result->SetError(TEXT("A play session is already running."));
		return Result;
	}

	StartPlaySession(Result, Options);
	return Result;
}

UAsyncFunctionResultVoid* UEditorAppToolset::StopPIE()
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (!GEditor)
	{
		Result->SetError(TEXT("Editor not found."));
		return Result;
	}
	if (!GEditor->IsPlayingSessionInEditor())
	{
		Result->SetError(TEXT("A play session is not currently running."));
		return Result;
	}

	FPIEShutdownWatcher::Start(Result, /*TimeoutSeconds=*/30.0);
	GEditor->RequestEndPlayMap();
	return Result;
}

bool UEditorAppToolset::IsPIERunning()
{
	// Includes active play and online login before world creation.
	return GEditor && GEditor->IsPlayingSessionInEditor();
}

namespace
{
	using namespace UE::ToolsetRegistry::BitmapAnnotation;

	/**
	 * Build the view-projection matrix for the given viewport client using the
	 * engine-accurate FSceneView::ViewMatrices.GetWorldToClip() so projected points
	 * match exactly what the user sees on screen.
	 *
	 * Returns an empty optional if no scene is available (typically headless / no
	 * rendering): a captured framebuffer with overlay labels projected against a
	 * fabricated matrix would be misleading to a vision agent, so callers should
	 * surface that as a tool error rather than draw garbage.
	 */
	TOptional<FMatrix> GetAnnotationViewProjectionMatrix(FEditorViewportClient* ViewportClient)
	{
		if (!ViewportClient || !ViewportClient->Viewport || !ViewportClient->GetScene())
		{
			return {};
		}

		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
			ViewportClient->Viewport, ViewportClient->GetScene(), ViewportClient->EngineShowFlags));
		FSceneView* SceneView = ViewportClient->CalcSceneView(&ViewFamily);
		if (!SceneView)
		{
			return {};
		}
		// Copy out while SceneView and ViewFamily are still alive.
		return SceneView->ViewMatrices.GetWorldToClip();
	}

	/**
	 * Returns true for actors that exist in most levels but aren't meaningful to label
	 * for a vision agent: world settings, nav data, game mode, game session, light /
	 * physics / volume markers, etc.
	 *
	 * The strategy is layered so renames of individual engine classes don't silently
	 * fall through:
	 *   1. AInfo subclasses are conceptually "info" / management actors (WorldSettings,
	 *      GameMode, GameState, PlayerState, GameSession, GameNetworkManager,
	 *      NavigationSystemBase, etc.) — Epic groups these explicitly.
	 *   2. Actors with no UPrimitiveComponent have nothing to look at — pure logic /
	 *      data actors (LevelScriptActor, AtmosphericFog, etc.).
	 *   3. A small explicit allow-list catches stragglers that have primitives but
	 *      are still uninteresting to the agent (level bounds, default physics volume,
	 *      reflection captures, group actors).
	 */
	bool IsManagementActor(AActor* Actor)
	{
		if (!Actor)
		{
			return true;
		}

		if (Actor->IsA<AInfo>())
		{
			return true;
		}

		TArray<UPrimitiveComponent*> Primitives;
		Actor->GetComponents<UPrimitiveComponent>(Primitives);
		if (Primitives.IsEmpty())
		{
			return true;
		}

		static const UClass* const ManagementClasses[] = {
			ALevelBounds::StaticClass(),
			ADefaultPhysicsVolume::StaticClass(),
			ASphereReflectionCapture::StaticClass(),
			AGroupActor::StaticClass(),
			ALevelScriptActor::StaticClass(), // Designer could attach a primitive; never user-meaningful regardless.
		};
		for (const UClass* ManagementClass : ManagementClasses)
		{
			if (Actor->IsA(ManagementClass))
			{
				return true;
			}
		}
		return false;
	}

}

FViewportCapture UEditorAppToolset::CaptureViewport(
	TOptional<FTransform> CaptureTransform,
	TOptional<FViewportAnnotationConfig> Annotations,
	bool bShowUI)
{
	using namespace UE::ToolsetRegistry::BitmapAnnotation;

	FViewportCapture Out;

	// --- 1. Find the active level viewport and capture its framebuffer ----------------------
	// Use GCurrentLevelEditingViewportClient to match the idiom used elsewhere in this
	// toolset (GetCameraTransform / GetVisibleActors) — it's the currently-focused level
	// editing viewport client, which is what the user actually sees.
	FEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
	if (!ViewportClient || !ViewportClient->Viewport)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no current level camera."));
		return Out;
	}

	FViewport* Viewport = ViewportClient->Viewport;
	const FIntPoint Size = Viewport->GetSizeXY();
	if (Size.X <= 0 || Size.Y <= 0)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Viewport has zero size."));
		return Out;
	}

	// Save the viewport state we may modify (camera pose + UI show flags). We use the
	// low-level SetViewLocation / SetViewRotation rather than SetViewLocationForOrbiting so
	// the orbit pivot isn't disturbed — restore is then a clean round-trip. ON_SCOPE_EXIT
	// guarantees restoration on every return path, including failures.
	const FVector SavedLocation = ViewportClient->GetViewLocation();
	const FRotator SavedRotation = ViewportClient->GetViewRotation();
	const bool bSavedModeWidgets = ViewportClient->EngineShowFlags.ModeWidgets != 0;
	const bool bSavedSelectionOutline = ViewportClient->EngineShowFlags.SelectionOutline != 0;
	const bool bSavedSelection = ViewportClient->EngineShowFlags.Selection != 0;

	const bool bModifyTransform = CaptureTransform.IsSet();
	const bool bModifyShowFlags = !bShowUI;

	if (bModifyTransform)
	{
		ViewportClient->SetViewLocation(CaptureTransform->GetLocation());
		ViewportClient->SetViewRotation(CaptureTransform->Rotator());
	}
	if (bModifyShowFlags)
	{
		ViewportClient->EngineShowFlags.SetModeWidgets(false);
		ViewportClient->EngineShowFlags.SetSelectionOutline(false);
		ViewportClient->EngineShowFlags.SetSelection(false);
	}

	ON_SCOPE_EXIT
	{
		if (bModifyTransform)
		{
			ViewportClient->SetViewLocation(SavedLocation);
			ViewportClient->SetViewRotation(SavedRotation);
		}
		if (bModifyShowFlags)
		{
			ViewportClient->EngineShowFlags.SetModeWidgets(bSavedModeWidgets);
			ViewportClient->EngineShowFlags.SetSelectionOutline(bSavedSelectionOutline);
			ViewportClient->EngineShowFlags.SetSelection(bSavedSelection);
		}
	};

	// GetViewportScreenShot reads the *current* framebuffer. Redraw unconditionally
	// to pick up all recent edits.
	Viewport->Draw();

	TArray<FColor> Bitmap;
	if (!GetViewportScreenShot(Viewport, Bitmap))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to capture viewport framebuffer."));
		return Out;
	}

	// GetViewportScreenShot returns pixels with varying alpha; force opaque so the PNG output
	// is a normal RGB image rather than something with transparent holes.
	constexpr bool bForceOpaque = true;

	// Camera fields reflect the capture pose, not the (about-to-be-restored) live pose.
	Out.CameraLocation = ViewportClient->GetViewLocation();
	Out.CameraRotation = ViewportClient->GetViewRotation();
	Out.CameraFOV      = ViewportClient->ViewFOV;

	// Plain capture: skip annotation overlay, encode the framebuffer as-is, and return.
	if (!Annotations.IsSet())
	{
		if (!Out.Image.SetFromImageView(FImageView(Bitmap.GetData(), Size.X, Size.Y), bForceOpaque))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to encode viewport screenshot."));
		}
		return Out;
	}

	const FViewportAnnotationConfig& Config = Annotations.GetValue();
	Out.Grid.SpacingCm = Config.GridSpacing;
	Out.Grid.ExtentCm = Config.GridExtent;
	Out.Grid.Height = Config.GridHeight;

	// Wrap the framebuffer in a canvas so drawing primitives don't need to re-thread
	// Bitmap + Size through every call.
	FBitmapCanvas Canvas(Bitmap, Size);

	// --- 2. Build the view-projection matrix used for all overlay projections ---------------
	// Bail out cleanly if there's no usable scene (typically headless): rendering overlay
	// labels against a fabricated VP matrix would produce a confusing "almost-right" image.
	const TOptional<FMatrix> ViewProjOpt = GetAnnotationViewProjectionMatrix(ViewportClient);
	if (!ViewProjOpt.IsSet())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Annotated viewport capture requires a renderable scene; none is available."));
		return Out;
	}
	const FMatrix& ViewProj = ViewProjOpt.GetValue();
	const FVector CamLoc = Out.CameraLocation;
	const FVector CamFwd = Out.CameraRotation.Vector();

	// --- 3. Draw the multi-LOD 3D grid ------------------------------------------------------
	// GridSpacing <= 0 disables the grid entirely.
	if (Config.GridSpacing > 0.f)
	{
		DrawWorldGrid(Canvas, ViewProj, CamLoc, CamFwd,
			Config.GridSpacing, Config.GridExtent, Config.GridHeight, Config.MaxLabelDistance);
	}

	// --- 4. Collect labeled actors and lay out their text ----------------------------------
	// MaxLabelDistance <= 0 disables actor labels entirely.
	if (Config.MaxLabelDistance > 0.f)
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (World)
		{
			// Collect candidates from the actor iterator. FActorEntry is intentionally a
			// superset of BitmapAnnotation::FActorLabelCandidate: the renderer only needs
			// what's drawn (text + screen pos + scale), while we also need Name/Class/
			// WorldPos/Distance to populate the public FViewportLabel output. Keeping
			// the rendering struct minimal lets it stay decoupled from FViewportLabel.
			struct FActorEntry
			{
				FString Name;
				FString DisplayLabel;
				UClass* Class = nullptr;
				FVector WorldPos = FVector::ZeroVector;
				int32 ScreenX = 0;
				int32 ScreenY = 0;
				float Distance = 0.f;
				int32 TextScale = 1;
			};
			TArray<FActorEntry> Entries;

			for (TActorIterator<AActor> It(World); It; ++It)
			{
				AActor* Actor = *It;
				if (!Actor || Actor->IsPendingKillPending() || Actor->IsHiddenEd())
				{
					continue;
				}
				if (Actor->HasAnyFlags(RF_Transient))
				{
					continue;
				}

				UClass* ActorClass = Actor->GetClass();

				if (Config.ClassFilter && !ActorClass->IsChildOf(Config.ClassFilter))
				{
					continue;
				}
				if (IsManagementActor(Actor))
				{
					continue;
				}

				const FVector ActorLocation = Actor->GetActorLocation();
				const float Distance = FVector::Dist(CamLoc, ActorLocation);
				if (Distance > Config.MaxLabelDistance)
				{
					continue;
				}

				int32 ScreenX, ScreenY;
				if (!ProjectWorldToScreen(ActorLocation, ViewProj, Size, ScreenX, ScreenY))
				{
					continue;
				}
				// Allow a small off-screen margin so partially-off labels can still anchor.
				if (ScreenX < -100 || ScreenX >= Size.X + 100 || ScreenY < -50 || ScreenY >= Size.Y + 50)
				{
					continue;
				}

				// Preserve the canonical (level-unique) name as identity; the drawn label
				// uses the friendlier GetActorLabel if available, but that isn't unique so
				// we don't rely on it for reference.
				const FString ActorName = Actor->GetName();
				FString DisplayLabel = Actor->GetActorLabel();
				if (DisplayLabel.IsEmpty())
				{
					DisplayLabel = ActorName;
				}
				if (DisplayLabel.Len() > 30)
				{
					DisplayLabel = DisplayLabel.Left(27) + TEXT("...");
				}

				const FString PosStr = FString::Printf(TEXT(" @(%d,%d,%d)"),
					FMath::RoundToInt32(ActorLocation.X / 100.0),
					FMath::RoundToInt32(ActorLocation.Y / 100.0),
					FMath::RoundToInt32(ActorLocation.Z / 100.0));

				FActorEntry Entry;
				Entry.Name         = ActorName;
				Entry.DisplayLabel = DisplayLabel + PosStr;
				Entry.Class        = ActorClass;
				Entry.WorldPos     = ActorLocation;
				Entry.ScreenX      = ScreenX;
				Entry.ScreenY      = ScreenY;
				Entry.Distance     = Distance;
				Entry.TextScale    = (Distance < 2000.f) ? 2 : 1;
				Entries.Add(MoveTemp(Entry));
			}

			// Nearest actors get first dibs on label placement.
			Entries.Sort([](const FActorEntry& A, const FActorEntry& B)
			{
				return A.Distance < B.Distance;
			});

			// Cap labels to keep the image readable and bound the layout work.
			// Caller can override via Config.MaxLabels; <= 0 disables the cap.
			if (Config.MaxLabels > 0 && Entries.Num() > Config.MaxLabels)
			{
				Entries.SetNum(Config.MaxLabels);
			}

			// Build candidate list for the rendering pass and emit public output entries.
			TArray<FActorLabelCandidate> Candidates;
			Candidates.Reserve(Entries.Num());
			Out.LabeledActors.Reserve(Out.LabeledActors.Num() + Entries.Num());

			for (const FActorEntry& Entry : Entries)
			{
				FActorLabelCandidate Cand;
				Cand.DisplayLabel = Entry.DisplayLabel;
				Cand.ScreenX      = Entry.ScreenX;
				Cand.ScreenY      = Entry.ScreenY;
				Cand.TextScale    = Entry.TextScale;
				Candidates.Add(MoveTemp(Cand));

				FViewportLabel OutLabel;
				OutLabel.Name           = Entry.Name;
				OutLabel.Label          = Entry.DisplayLabel;
				OutLabel.Class          = Entry.Class;
				OutLabel.ScreenPosition = FIntPoint(Entry.ScreenX, Entry.ScreenY);
				OutLabel.WorldLocation  = Entry.WorldPos;
				OutLabel.DistanceCm     = Entry.Distance;
				Out.LabeledActors.Add(MoveTemp(OutLabel));
			}

			DrawActorLabels(Canvas, Candidates);
		}
	}

	// --- 5. Encode result -------------------------------------------------------------------
	if (!Out.Image.SetFromImageView(FImageView(Bitmap.GetData(), Size.X, Size.Y), bForceOpaque))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to encode annotated viewport screenshot."));
		return Out;
	}

	return Out;
}


void UEditorAppToolset::ShowNotification(const FString& Message, EEditorNotificationState State, float ExpireDuration)
{
	// Map the toolset enum onto Slate's completion state, which drives the icon.
	SNotificationItem::ECompletionState CompletionState = SNotificationItem::CS_None;
	switch (State)
	{
	case EEditorNotificationState::Pending: CompletionState = SNotificationItem::CS_Pending; break;
	case EEditorNotificationState::Success: CompletionState = SNotificationItem::CS_Success; break;
	case EEditorNotificationState::Fail:    CompletionState = SNotificationItem::CS_Fail;    break;
	case EEditorNotificationState::None:    CompletionState = SNotificationItem::CS_None;    break;
	}

	FNotificationInfo Info(FText::FromString(Message));
	Info.ExpireDuration = ExpireDuration;
	Info.bUseSuccessFailIcons = true;
	Info.bFireAndForget = true;

	TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info);
	if (Item.IsValid())
	{
		Item->SetCompletionState(CompletionState);
	}
}

void UEditorAppToolset::SetViewportViewMode(TEnumAsByte<EViewModeIndex> ViewMode)
{
	FLevelEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
	if (!ViewportClient)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No active level editor viewport."));
		return;
	}

	ViewportClient->SetViewMode(ViewMode);
	ViewportClient->Invalidate();
}

TArray<FShowFlagInfo> UEditorAppToolset::ListShowFlags()
{
	// Static catalog — independent of any viewport. Walks every built-in and custom
	// show flag via FEngineShowFlags' visitor interface, recording its display name
	// and editor group.
	struct FShowFlagInfoCollector
	{
		TArray<FShowFlagInfo> Infos;

		void Collect(const FString& Name)
		{
			FShowFlagInfo Info;
			Info.Name = Name;
			FText DisplayName;
			Info.DisplayName = FEngineShowFlags::FindShowFlagDisplayName(Name, DisplayName)
				? DisplayName.ToString() : Name;

			Info.Group = ToEditorShowFlagGroup(FEngineShowFlags::FindShowFlagGroup(*Name));
			Infos.Add(MoveTemp(Info));
		}
		bool OnEngineShowFlag(uint32 Index, const FString& Name) { Collect(Name); return true; }
		bool OnCustomShowFlag(uint32 Index, const FString& Name) { Collect(Name); return true; }
	};

	FShowFlagInfoCollector Collector;
	FEngineShowFlags::IterateAllFlags(Collector);
	Collector.Infos.Sort([](const FShowFlagInfo& A, const FShowFlagInfo& B) { return A.Name < B.Name; });
	return Collector.Infos;
}

bool UEditorAppToolset::GetShowFlag(const FString& FlagName)
{
	FLevelEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
	if (!ViewportClient)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No active level editor viewport."));
		return false;
	}

	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*FlagName);
	if (FlagIndex == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Unknown show flag '%s'."), *FlagName));
		return false;
	}

	return ViewportClient->EngineShowFlags.GetSingleFlag(FlagIndex);
}

void UEditorAppToolset::SetShowFlag(const FString& FlagName, bool bEnabled)
{
	FLevelEditorViewportClient* ViewportClient = GCurrentLevelEditingViewportClient;
	if (!ViewportClient)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No active level editor viewport."));
		return;
	}

	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*FlagName);
	if (FlagIndex == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Unknown show flag '%s'."), *FlagName));
		return;
	}

	ViewportClient->EngineShowFlags.SetSingleFlag(FlagIndex, bEnabled);
	ViewportClient->Invalidate();
}

TArray<FString> UEditorAppToolset::ListEditorModes()
{
	TArray<FString> ModeIds;
	UAssetEditorSubsystem* AssetEditorSubsystem =
		GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!AssetEditorSubsystem)
	{
		return ModeIds;
	}
	for (const FEditorModeInfo& Info : AssetEditorSubsystem->GetEditorModeInfoOrderedByPriority())
	{
		ModeIds.Add(Info.ID.ToString());
	}
	return ModeIds;
}

TArray<FString> UEditorAppToolset::GetActiveEditorModes()
{
	TArray<FString> ActiveIds;
	UAssetEditorSubsystem* AssetEditorSubsystem =
		GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!AssetEditorSubsystem)
	{
		return ActiveIds;
	}
	FEditorModeTools& ModeTools = GLevelEditorModeTools();
	for (const FEditorModeInfo& Info : AssetEditorSubsystem->GetEditorModeInfoOrderedByPriority())
	{
		if (ModeTools.IsModeActive(Info.ID))
		{
			ActiveIds.Add(Info.ID.ToString());
		}
	}
	return ActiveIds;
}

void UEditorAppToolset::SetEditorMode(const FString& ModeId)
{
	if (!GEditor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Editor not found."));
		return;
	}
	if (GEditor->PlayWorld)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Cannot change the editor mode while a play session is active."));
		return;
	}

	FEditorModeTools& ModeTools = GLevelEditorModeTools();

	// Empty or "EM_Default" returns to the standard placement/select mode.
	if (ModeId.IsEmpty() || ModeId == TEXT("EM_Default"))
	{
		ModeTools.ActivateDefaultMode();
		return;
	}

	const FEditorModeID Mode(*ModeId);
	UAssetEditorSubsystem* AssetEditorSubsystem =
		GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	FEditorModeInfo ModeInfo;
	if (!AssetEditorSubsystem || !AssetEditorSubsystem->FindEditorModeInfo(Mode, ModeInfo))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Unknown editor mode '%s'. Use ListEditorModes to discover valid IDs."), *ModeId));
		return;
	}

	ModeTools.ActivateMode(Mode, /*bToggle=*/false);
}

TArray<FName> UEditorAppToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (Provider->IsRestricted() || Provider->GetGrantedRoles().Contains(TEXT("VKCreateUGC")))
	{
		// A restricted host, or any Valkyrie session, runs the game its own way (Fortnite's Valkyrie
		// editor plays via PIC and disables PIE outright), so driving editor PIE underneath it does not
		// produce a session the agent can reason about.
		return {
			GET_FUNCTION_NAME_CHECKED(UEditorAppToolset, StartPIE),
			GET_FUNCTION_NAME_CHECKED(UEditorAppToolset, StopPIE),
			GET_FUNCTION_NAME_CHECKED(UEditorAppToolset, IsPIERunning)
		};
	}

	return {};
}
