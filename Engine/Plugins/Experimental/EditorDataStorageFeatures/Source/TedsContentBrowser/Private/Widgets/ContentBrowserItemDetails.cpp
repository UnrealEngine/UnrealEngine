// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContentBrowserItemWidgets.h"

#include "ActorFactories/ActorFactory.h"
#include "AssetRegistry/AssetIdentifier.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "CanvasTypes.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ContentBrowserItemWidgetFactory.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Editor.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "EditorViewportClient.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AxisDisplayInfo.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialInterface.h"
#include "NavigableContentViewSettings.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PreviewScene.h"
#include "SEditorViewport.h"
#include "SceneView.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Subsystems/PlacementSubsystem.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UnrealWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "ContentBrowserItemDetails"

namespace TedsContentBrowser::Private
{
	// The height of the preview area, the large thumbnail of the asset preview of the Content Browser
	constexpr float PreviewAreaHeight = 256.f;

	// The mesh which shows a material in the preview world, as the material editor shows it
	static const TCHAR* const MaterialPreviewMeshPath = TEXT("/Engine/EditorMeshes/EditorSphere.EditorSphere");

	// The tag of each actor which exists when the preview world is made, such as its world settings. RemoveShownAsset keeps the actors
	// with this tag
	static const FName PreviewWorldActorTag(TEXT("ContentBrowserPreviewWorldActor"));

	// Returns the box around the visible parts of Element, else an invalid box
	static FBox GetPlacedElementBox(const FTypedElementHandle& Element)
	{
		FBox Box(ForceInit);
		// The world interface of an actor gives the bounds of its root component only, which is an empty scene component in many
		// actor Blueprints
		const TTypedElement<ITypedElementObjectInterface> ObjectElement = UTypedElementRegistry::GetInstance()->GetElement<ITypedElementObjectInterface>(Element);
		if (const AActor* Actor = ObjectElement ? ObjectElement.GetObjectAs<AActor>() : nullptr)
		{
			Box += Actor->GetComponentsBoundingBox(/*bNonColliding=*/ true, /*bIncludeFromChildActors=*/ true);
		}
		// The world interface of an entity gives the bounds of its components
		const TTypedElement<ITypedElementWorldInterface> WorldElement = UTypedElementRegistry::GetInstance()->GetElement<ITypedElementWorldInterface>(Element);
		FBoxSphereBounds Bounds(ForceInitToZero);
		if (WorldElement && WorldElement.GetBounds(Bounds) && Bounds.SphereRadius > 0.f)
		{
			Box += Bounds.GetBox();
		}
		return Box;
	}

	FItemPreviewWorld::FItemPreviewWorld() = default;

	FItemPreviewWorld::~FItemPreviewWorld()
	{
		RemoveShownAsset();
	}

	// Returns the path of the preview mesh which previews the asset while that mesh is not loaded: the mesh of a Physics Asset, or of the
	// Skeleton of a Skeleton, an Anim Blueprint or an animation. An empty path for an asset with no preview mesh. Unset for any other asset.
	// UActorFactorySkeletalMesh loads that mesh to answer, and finds and sets one when the Skeleton has none. UActorFactoryPhysicsAsset
	// loads it to spawn the actor
	static TOptional<FSoftObjectPath> FindUnloadedPreviewMesh(const FAssetData& Asset)
	{
		// A skeletal mesh is its own preview, though its tags also name its Skeleton
		if (Asset.IsInstanceOf<USkeletalMesh>())
		{
			return {};
		}
		// A Skeleton and a Physics Asset name their preview mesh in the PreviewSkeletalMesh tag
		FAssetData PreviewMeshOwner = Asset;
		if (!Asset.IsInstanceOf<USkeleton>() && !Asset.IsInstanceOf<UPhysicsAsset>())
		{
			FString SkeletonPath;
			if (!Asset.GetTagValue(TEXT("TargetSkeleton"), SkeletonPath) && !Asset.GetTagValue(TEXT("Skeleton"), SkeletonPath))
			{
				return {};
			}
			PreviewMeshOwner = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(SkeletonPath));
		}
		FString PreviewMeshPath;
		PreviewMeshOwner.GetTagValue(TEXT("PreviewSkeletalMesh"), PreviewMeshPath);
		const FSoftObjectPath PreviewMesh(PreviewMeshPath);
		if (!PreviewMesh.IsNull() && PreviewMesh.ResolveObject())
		{
			return {};
		}
		return PreviewMesh;
	}

	// Returns true once Asset is loaded and no load still reads it, such as after a click on Load in another tab
	static bool IsAssetFullyLoaded(const FAssetData& Asset)
	{
		const UObject* Object = Asset.GetSoftObjectPath().ResolveObject();
		return Object && !Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
	}

	bool FItemPreviewWorld::CanShowAsset(const FAssetData& Asset)
	{
		// Some placement factories load the asset to answer, such as UVersePrefabEntityPlacementFactory for a class, so the factories
		// answer only for a loaded asset
		if (!IsAssetFullyLoaded(Asset))
		{
			return true;
		}
		if (FindUnloadedPreviewMesh(Asset).IsSet())
		{
			return false;
		}
		// The sphere shows only a surface material, not a post process or user interface material. A translucent material writes no
		// depth, so the background material of the preview world, which tests the depth, would paint over it
		if (const UMaterialInterface* Material = Cast<UMaterialInterface>(Asset.FastGetAsset()))
		{
			const UMaterial* BaseMaterial = Material->GetMaterial();
			return BaseMaterial && BaseMaterial->MaterialDomain == MD_Surface && !IsTranslucentBlendMode(*Material);
		}
		UPlacementSubsystem* Placement = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr;
		return Placement && Placement->FindAssetFactoryFromAssetData(Asset);
	}

	FPreviewScene& FItemPreviewWorld::GetScene()
	{
		if (!Scene)
		{
			// The lights and the ambient light of FThumbnailPreviewScene, so each side of the asset has light. FAdvancedPreviewScene is
			// not used: it adds a floor through the middle of a material sphere, and loads its sky and floor assets when it is made
			Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues()
				.SetLightRotation(FRotator(304.736f, 39.84f, 0.f))
				.SetLightBrightness(0.2f)
				.SetSkyBrightness(1.69f)
				// As the thumbnail scene, so a change of the preview world never enters the undo history
				.SetTransactional(false));
			auto AddLight = [this](const FRotator& Rotation, float Intensity, int32 ForwardShadingPriority)
			{
				UDirectionalLightComponent* Light = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				Light->Intensity = Intensity;
				Light->ForwardShadingPriority = ForwardShadingPriority;
				Scene->AddComponent(Light, FTransform(Rotation));
			};
			AddLight(FRotator(-40.f, -144.678f, 0.f), /*Intensity=*/ 5.f, /*ForwardShadingPriority=*/ 1);
			AddLight(FRotator(299.235f, 144.993f, 0.f), /*Intensity=*/ 1.f, /*ForwardShadingPriority=*/ 2);
			Scene->SetSkyCubemap(UThumbnailManager::Get().AmbientCubemap);
			for (TActorIterator<AActor> ActorIt(Scene->GetWorld()); ActorIt; ++ActorIt)
			{
				ActorIt->Tags.AddUnique(PreviewWorldActorTag);
			}
		}
		return *Scene;
	}

	// Returns a new expression of the type ExpressionType in Material
	template <typename ExpressionType>
	static ExpressionType* AddMaterialExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material);
		Material.GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	UMaterialInterface* FItemPreviewWorld::GetBackgroundMaterial()
	{
		if (BackgroundMaterial)
		{
			return BackgroundMaterial.Get();
		}
		// Before the tone curve, so the color divided by the exposure comes out of the exposure as the panel color. Built in code, so
		// the plugin has no material asset
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		BackgroundMaterial.Reset(Material);
		Material->MaterialDomain = MD_PostProcess;
		Material->BlendableLocation = BL_SceneColorAfterDOF;
		UMaterialExpressionSceneTexture* SceneDepth = AddMaterialExpression<UMaterialExpressionSceneTexture>(*Material);
		SceneDepth->SceneTextureId = PPI_SceneDepth;
		UMaterialExpressionComponentMask* Depth = AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Depth->R = true;
		Depth->Input.Connect(0, SceneDepth);

		UMaterialExpressionSceneTexture* SceneColor = AddMaterialExpression<UMaterialExpressionSceneTexture>(*Material);
		SceneColor->SceneTextureId = PPI_PostProcessInput0;
		UMaterialExpressionComponentMask* Color = AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Color->R = true;
		Color->G = true;
		Color->B = true;
		Color->Input.Connect(0, SceneColor);

		UMaterialExpressionConstant3Vector* PanelColor = AddMaterialExpression<UMaterialExpressionConstant3Vector>(*Material);
		PanelColor->Constant = FStyleColors::Recessed.GetSpecifiedColor();
		UMaterialExpressionEyeAdaptationInverse* UnexposedPanelColor = AddMaterialExpression<UMaterialExpressionEyeAdaptationInverse>(*Material);
		UnexposedPanelColor->LightValueInput.Connect(0, PanelColor);

		// A pixel with no asset has the depth of the far plane. The threshold is far behind any asset which the camera frames
		constexpr float BackgroundDepth = 1.e7f;
		UMaterialExpressionIf* IsBackground = AddMaterialExpression<UMaterialExpressionIf>(*Material);
		IsBackground->A.Connect(0, Depth);
		IsBackground->ConstB = BackgroundDepth;
		IsBackground->AGreaterThanB.Connect(0, UnexposedPanelColor);
		IsBackground->ALessThanB.Connect(0, Color);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, IsBackground);

		// With bIsPreviewMaterial, PostEditChange compiles the shaders and makes no new render state for each component of the editor,
		// as for the preview material of the material editor. Only the preview world draws this material
		Material->bIsPreviewMaterial = true;
		Material->PreEditChange(nullptr);
		Material->PostEditChange();
		return Material;
	}

	TOptional<FBoxSphereBounds> FItemPreviewWorld::ShowAsset(const FAssetData& Asset, const SWidget& Viewer)
	{
		RemoveShownAsset();
		ShownViewer = &Viewer;
		FPreviewScene& PreviewScene = GetScene();
		FBox Box(ForceInit);
		if (UMaterialInterface* Material = Cast<UMaterialInterface>(Asset.GetSoftObjectPath().ResolveObject()))
		{
			// No placement factory places a material, so the preview world shows it on a sphere, as the material editor does
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			Component->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, MaterialPreviewMeshPath));
			Component->SetMaterial(0, Material);
			PreviewScene.AddComponent(Component, FTransform::Identity);
			MaterialComponent = Component;
			Box += Component->Bounds.GetBox();
		}
		else if (UPlacementSubsystem* Placement = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr)
		{
			// The placement of a drop of the asset into a level viewport, so the preview world shows each asset type which the editor
			// places in a level
			FAssetPlacementInfo PlacementInfo;
			PlacementInfo.AssetToPlace = Asset;
			PlacementInfo.PreferredLevel = PreviewScene.GetWorld()->PersistentLevel;
			FPlacementOptions PlacementOptions;
			PlacementOptions.bIsCreatingPreviewElements = true;
			TArray<FTypedElementHandle> PlacedElements = Placement->PlaceAsset(PlacementInfo, PlacementOptions);
			// UEditorStaticMeshFactory places nothing when the placement info has no settings object, so the preview world spawns the
			// actor through its factory, as PlaceAssetUsingFactory does for a drop into a level viewport
			if (PlacedElements.IsEmpty())
			{
				UActorFactory* ActorFactory = Cast<UActorFactory>(Placement->FindAssetFactoryFromAssetData(Asset).GetObject());
				UObject* LoadedAsset = Asset.GetSoftObjectPath().ResolveObject();
				if (ActorFactory && LoadedAsset)
				{
					FActorSpawnParameters SpawnParams;
					SpawnParams.ObjectFlags = RF_Transient;
					SpawnParams.bTemporaryEditorActor = true;
					if (AActor* Actor = ActorFactory->CreateActor(
						LoadedAsset,
						PlacementInfo.PreferredLevel.Get(),
						FTransform::Identity,
						SpawnParams))
					{
						Actor->SetActorEnableCollision(false);
						PlacedElements.Add(UEngineElementsLibrary::AcquireEditorActorElementHandle(Actor));
					}
				}
			}
			for (const FTypedElementHandle& Element : PlacedElements)
			{
				Box += GetPlacedElementBox(Element);
			}
		}
		if (!Box.IsValid)
		{
			// The details show the thumbnail, so the preview world keeps no actor of the asset
			RemoveShownAsset();
			return {};
		}
		return FBoxSphereBounds(Box);
	}

	void FItemPreviewWorld::HideAsset(const SWidget& Viewer)
	{
		if (ShownViewer == &Viewer)
		{
			RemoveShownAsset();
		}
	}

	void FItemPreviewWorld::RemoveShownAsset()
	{
		ShownViewer = nullptr;
		// FPreviewScene::Uninitialize drops the world and the components of the scene at the engine pre-exit, which can come before the
		// destruction of the panel
		UWorld* World = Scene ? Scene->GetWorld() : nullptr;
		if (!IsValid(World))
		{
			MaterialComponent = nullptr;
			return;
		}
		if (MaterialComponent)
		{
			Scene->RemoveComponent(MaterialComponent);
			MaterialComponent = nullptr;
		}
		// Destroys each actor without PreviewWorldActorTag and keeps no handle, as other code can destroy or replace a placed actor,
		// such as a Force Delete or a compile of its Blueprint. The level entity actor of an entity prefab goes too: its destruction
		// removes the entities from the world, and the next placement makes a new one. DestroyActor removes a preview actor as
		// UUnrealEdEngine::DeleteActors does, with no garbage collection of the whole editor
		TArray<AActor*> PlacedActors;
		for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
		{
			if (!ActorIt->ActorHasTag(PreviewWorldActorTag))
			{
				PlacedActors.Add(*ActorIt);
			}
		}
		for (AActor* Actor : PlacedActors)
		{
			// The destruction of a parent actor destroys the actor of each of its child actor components, which the list can hold after it
			if (IsValid(Actor))
			{
				World->DestroyActor(Actor);
			}
		}
	}

	// Returns the metadata of the nearest ancestor of Widget with metadata of the type MetaDataType, such as the details panel, or null
	template <typename MetaDataType>
	static TSharedPtr<MetaDataType> FindAncestorMetaData(const SWidget& Widget)
	{
		for (TSharedPtr<SWidget> Ancestor = Widget.GetParentWidget(); Ancestor; Ancestor = Ancestor->GetParentWidget())
		{
			if (TSharedPtr<MetaDataType> MetaData = Ancestor->GetMetaData<MetaDataType>())
			{
				return MetaData;
			}
		}
		return nullptr;
	}

	// The camera of the preview world, which orbits the asset on a drag and zooms on the mouse wheel, with no gizmo
	class FItemPreviewViewportClient final : public FEditorViewportClient
	{
	public:
		FItemPreviewViewportClient(FPreviewScene& InPreviewScene, UMaterialInterface* InBackgroundMaterial)
			: FEditorViewportClient(nullptr, &InPreviewScene)
			, BackgroundMaterial(InBackgroundMaterial)
		{
			Widget->SetDefaultVisibility(false);
			// DrawCanvas draws the axes at the scale of the preview
			bDrawAxes = false;
			ViewportType = LVT_Perspective;
			// The direction of the camera of the thumbnails, from the default OrbitPitch and OrbitYaw of USceneThumbnailInfo
			SetViewRotation(FRotator(-11.25f, -112.5f, 0.f));
			bSetListenerPosition = false;
			// The lock turns a drag with the left mouse button into an orbit, as in the viewports of the asset editors
			bUsingOrbitCamera = true;
			bCameraLock = true;
			// With no eye adaptation, the renderer uses an exposure of 1, as for the thumbnails
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetEyeAdaptation(false);
			SetRealtime(true);
		}

		// The world has no sky, so its background has the color of the panel around it, also before BackgroundMaterial compiles
		virtual FLinearColor GetBackgroundColor() const override
		{
			FLinearColor Color = FStyleColors::Recessed.GetSpecifiedColor();
			Color.A = 1.f;
			return Color;
		}

		// A linear image with no tone curve, no vignette, no bloom and no local exposure, so the background keeps its color
		virtual void OverridePostProcessSettings(FSceneView& View) override
		{
			FPostProcessSettings& Settings = View.FinalPostProcessSettings;
			Settings.bOverride_ToneCurveAmount = true;
			Settings.ToneCurveAmount = 0.f;
			Settings.bOverride_ExpandGamut = true;
			Settings.ExpandGamut = 0.f;
			Settings.bOverride_VignetteIntensity = true;
			Settings.VignetteIntensity = 0.f;
			Settings.bOverride_BloomIntensity = true;
			Settings.BloomIntensity = 0.f;
			Settings.bOverride_LocalExposureHighlightContrastScale = true;
			Settings.LocalExposureHighlightContrastScale = 1.f;
			Settings.bOverride_LocalExposureShadowContrastScale = true;
			Settings.LocalExposureShadowContrastScale = 1.f;
			// OverridePostProcessSettings of the view turns the blendable into the material of a post process pass
			if (UMaterialInterface* Material = BackgroundMaterial.Get())
			{
				FPostProcessSettings BackgroundSettings;
				BackgroundSettings.AddBlendable(Material, /*InWeight=*/ 1.f);
				View.OverridePostProcessSettings(BackgroundSettings, /*Weight=*/ 1.f);
			}
		}

		// The sky light captures the ambient cubemap of the preview world, as FThumbnailPreviewScene::Tick does. The world ticks, as in
		// the viewport of the material editor, so a particle system or an animation of the shown asset plays
		virtual void Tick(float DeltaSeconds) override
		{
			FEditorViewportClient::Tick(DeltaSeconds);
			if (PreviewScene && PreviewScene->GetWorld())
			{
				PreviewScene->UpdateCaptureContents();
				PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
			}
		}

		// The preview world has no selection, so the camera orbits the center of the asset also when the editor setting orbits the
		// camera around the selection
		virtual bool GetPivotForOrbit(FVector& OutPivot) const override
		{
			OutPivot = OrbitPivot;
			return true;
		}

		// The axes of the editor viewports, which DrawAxes places at a fixed distance from the corner, near the center of a small
		// preview. They scale with the preview, down to half their size
		virtual void DrawCanvas(FViewport& InViewport, FSceneView& View, FCanvas& Canvas) override
		{
			FEditorViewportClient::DrawCanvas(InViewport, View, Canvas);
			const FVector2f Size = FVector2f(InViewport.GetSizeXY()) / Canvas.GetDPIScale();
			const float Scale = FMath::Clamp(FMath::Min(Size.X, Size.Y) / PreviewAreaHeight, 0.5f, 1.f);
			// DrawAxes places the axes from the bottom of the viewport, which the scale moves up, so the translation moves them back
			Canvas.PushRelativeTransform(FScaleMatrix(FVector(Scale, Scale, 1.f)) * FTranslationMatrix(FVector(0.f, Size.Y * (1.f - Scale), 0.f)));
			DrawAxes(&InViewport, &Canvas, nullptr, AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
			Canvas.PopTransform();
		}

		using FEditorViewportClient::Draw;

		virtual void Draw(const FViewportDrawContext& DrawContext) override
		{
			FEditorViewportClient::Draw(DrawContext);
			bHasDrawn = true;
		}

	public:
		// The center of the shown asset, which the camera orbits
		FVector OrbitPivot = FVector::ZeroVector;

		// True once the preview world is drawn in the render target of the viewport
		bool bHasDrawn = false;

	private:
		// The material of FItemPreviewWorld::GetBackgroundMaterial. The preview world keeps it alive
		TWeakObjectPtr<UMaterialInterface> BackgroundMaterial;
	};

	// The view of the preview world of the details panel
	class SItemPreviewViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SItemPreviewViewport) {}
		SLATE_END_ARGS()

		// Bounds are the bounds of the shown asset, which the camera orbits. The camera frames Bounds, or takes Camera when it is set
		void Construct(
			const FArguments& InArgs,
			const TSharedRef<FItemPreviewWorld>& InPreviewWorld,
			const FBoxSphereBounds& Bounds,
			const TOptional<FItemDetailsCamera>& Camera)
		{
			PreviewWorld = InPreviewWorld;
			SEditorViewport::Construct(SEditorViewport::FArguments());
			ViewportClient->OrbitPivot = Bounds.Origin;
			if (Camera)
			{
				ViewportClient->SetViewLocation(Camera->Location);
				ViewportClient->SetViewRotation(Camera->Rotation);
				ViewportClient->SetLookAtLocation(Camera->LookAt);
			}
			else
			{
				ViewportClient->FocusViewportOnBox(Bounds.GetBox(), /*bInstant=*/ true);
			}
		}

		FItemDetailsCamera GetCamera() const
		{
			return FItemDetailsCamera{
				.Location = ViewportClient->GetViewLocation(),
				.Rotation = ViewportClient->GetViewRotation(),
				.LookAt = ViewportClient->GetLookAtLocation() };
		}

		// Returns true once the render target of the viewport holds an image of the preview world. The first paint of the viewport
		// makes the render target, and shows it before the editor draws the preview world in it, the next frame
		bool HasDrawnImage() const
		{
			return ViewportClient && ViewportClient->bHasDrawn;
		}

	protected:
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
		{
			ViewportClient = MakeShared<FItemPreviewViewportClient>(PreviewWorld->GetScene(), PreviewWorld->GetBackgroundMaterial());
			return ViewportClient.ToSharedRef();
		}

	private:
		// The preview world stays while the viewport draws it, also when the details panel goes first
		TSharedPtr<FItemPreviewWorld> PreviewWorld;

		TSharedPtr<FItemPreviewViewportClient> ViewportClient;
	};

	// The preview area of the details: the preview world of a loaded asset which it can show, else the thumbnail of the asset, else
	// the preview widget of an item with no asset
	class SItemDetailsPreview final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SItemDetailsPreview) {}
			SLATE_ARGUMENT(FAssetData, Asset)
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Preview)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Asset = InArgs._Asset;
			Preview = InArgs._Preview;
			SAssignNew(ContentBox, SBox)
				.HeightOverride(PreviewAreaHeight)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill);
			ChildSlot
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
				.Padding(0.f)
				// SItemDetailsLayout can give the preview less than PreviewAreaHeight
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					ContentBox.ToSharedRef()
				]
			];
			if (Asset.IsValid())
			{
				// The asset can load anywhere in the editor, such as in an asset editor or with the Load button
				FCoreUObjectDelegates::OnAssetLoaded.AddSP(this, &SItemDetailsPreview::OnAssetLoaded);
			}
			if (Asset.IsValid() && IsAssetLoaded() && FItemPreviewWorld::CanShowAsset(Asset))
			{
				// The details panel holds the details only after it builds them, and the preview world is in the metadata of the panel,
				// so the update waits for the first paint of this widget
				RequestContentUpdate();
			}
			else
			{
				UpdateContent();
			}
		}

		virtual ~SItemDetailsPreview() override
		{
			FCoreUObjectDelegates::OnAssetLoaded.RemoveAll(this);
			// Only for a new build of the same rows, so the details of other rows, such as an asset which shows its preview world after
			// a click on the Load button, do not take this camera
			if (DetailsView && Viewport && DetailsView->bShowsSameRows)
			{
				DetailsView->Camera = Viewport->GetCamera();
			}
			if (PreviewWorld)
			{
				PreviewWorld->HideAsset(*this);
			}
		}

	private:
		bool IsAssetLoaded() const
		{
			return IsAssetFullyLoaded(Asset);
		}

		// Shows Content in the preview area and lays it out now, as the active timer of RequestContentUpdate runs in the paint of this
		// widget, after the layout of the frame
		void SetContent(const TSharedRef<SWidget>& Content)
		{
			ContentBox->SetContent(Content);
			ContentBox->SlatePrepass(GetPrepassLayoutScaleMultiplier());
		}

		// Updates the content at the next paint of this widget, once for all the requests before it
		void RequestContentUpdate()
		{
			if (!PendingContentUpdate.IsValid())
			{
				PendingContentUpdate = RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SItemDetailsPreview::OnPendingContentUpdate));
			}
		}

		EActiveTimerReturnType OnPendingContentUpdate(double InCurrentTime, float InDeltaTime)
		{
			PendingContentUpdate.Reset();
			UpdateContent();
			return EActiveTimerReturnType::Stop;
		}

		void UpdateContent()
		{
			if (!Asset.IsValid())
			{
				SetContent(Preview ? Preview.ToSharedRef() : SNullWidget::NullWidget);
				return;
			}
			// The panel never loads the asset. The Load button loads it on demand
			const bool bIsLoaded = IsAssetLoaded();
			const bool bCanShowInPreviewWorld = FItemPreviewWorld::CanShowAsset(Asset);
			AwaitedPreviewMesh = bIsLoaded ? FindUnloadedPreviewMesh(Asset).Get(FSoftObjectPath()) : FSoftObjectPath();
			if (bCanShowInPreviewWorld && bIsLoaded && !PreviewWorld)
			{
				PreviewWorld = FindAncestorMetaData<FItemPreviewWorld>(*this);
				DetailsView = FindAncestorMetaData<FItemDetailsView>(*this);
			}
			const TOptional<FBoxSphereBounds> Bounds = (bCanShowInPreviewWorld && bIsLoaded && PreviewWorld)
				? PreviewWorld->ShowAsset(Asset, *this)
				: TOptional<FBoxSphereBounds>();
			Viewport.Reset();
			if (Bounds)
			{
				TOptional<FItemDetailsCamera> Camera;
				if (DetailsView && DetailsView->bShowsSameRows)
				{
					Camera = DetailsView->Camera;
				}
				if (DetailsView)
				{
					DetailsView->Camera.Reset();
				}
				Viewport = SNew(SItemPreviewViewport, PreviewWorld.ToSharedRef(), Bounds.GetValue(), Camera);
				SetContent(
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						Viewport.ToSharedRef()
					]
					// The background of the preview area covers the viewport until its render target holds an image
					+ SOverlay::Slot()
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
						.Visibility_Lambda([WeakViewport = TWeakPtr<SItemPreviewViewport>(Viewport)]()
						{
							const TSharedPtr<SItemPreviewViewport> PinnedViewport = WeakViewport.Pin();
							return (PinnedViewport && PinnedViewport->HasDrawnImage()) ? EVisibility::Collapsed : EVisibility::Visible;
						})
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Bottom)
					.Padding(8.f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PreviewWorldHint", "Drag to orbit, scroll to zoom"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]);
				return;
			}

			// The thumbnail renders the asset live while the mouse is over it once the asset is loaded, as the thumbnails of the
			// Content Browser
			Thumbnail = MakeShared<FAssetThumbnail>(
				Asset,
				static_cast<uint32>(PreviewAreaHeight),
				static_cast<uint32>(PreviewAreaHeight),
				UThumbnailManager::Get().GetSharedThumbnailPool());
			FAssetThumbnailConfig ThumbnailConfig;
			ThumbnailConfig.bAllowRealTimeOnHovered = true;
			const TSharedRef<SOverlay> Overlay = SNew(SOverlay)
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					// The thumbnail shrinks with a smaller preview area
					SNew(SScaleBox)
					.Stretch(EStretch::ScaleToFit)
					.StretchDirection(EStretchDirection::DownOnly)
					[
						SNew(SBox)
						.WidthOverride(PreviewAreaHeight)
						.HeightOverride(PreviewAreaHeight)
						[
							Thumbnail->MakeThumbnailWidget(ThumbnailConfig)
						]
					]
				];
			// Only an unloaded asset gets the Load button. A loaded asset with no visible part, such as a sound, shows its thumbnail alone
			if (!bIsLoaded)
			{
				Overlay->AddSlot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Bottom)
					.Padding(8.f)
					[
						SNew(SButton)
						.Text(bIsLoading ? LOCTEXT("LoadingAsset", "Loading") : LOCTEXT("LoadAsset", "Load"))
						.ToolTipText(LOCTEXT("LoadAssetToolTip", "Load the asset, to show it in a preview world if the editor can place it"))
						.IsEnabled(!bIsLoading)
						.OnClicked(this, &SItemDetailsPreview::OnLoadClicked)
					];
			}
			SetContent(Overlay);
		}

		void OnAssetLoaded(UObject* LoadedAsset)
		{
			// The update waits for the next paint of this widget, so the placement of the asset in the preview world runs after the load
			const bool bIsShownAsset = LoadedAsset && LoadedAsset == Asset.GetSoftObjectPath().ResolveObject();
			const bool bIsAwaitedPreviewMesh = LoadedAsset && !AwaitedPreviewMesh.IsNull() && LoadedAsset == AwaitedPreviewMesh.ResolveObject();
			if (bIsShownAsset || bIsAwaitedPreviewMesh)
			{
				RequestContentUpdate();
			}
		}

		FReply OnLoadClicked()
		{
			// An asynchronous load, so the editor stays usable while a large asset loads
			bIsLoading = true;
			UpdateContent();
			Asset.GetSoftObjectPath().LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateSP(this, &SItemDetailsPreview::OnLoadFinished));
			return FReply::Handled();
		}

		void OnLoadFinished(const FSoftObjectPath& AssetPath, UObject* LoadedAsset)
		{
			bIsLoading = false;
			// The same update as the one of OnAssetLoaded for a loaded asset. A failed load shows the Load button again
			RequestContentUpdate();
		}

		FAssetData Asset;

		TSharedPtr<SWidget> Preview;

		TSharedPtr<SBox> ContentBox;

		// The thumbnail of the asset, which the thumbnail widget does not keep alive
		TSharedPtr<FAssetThumbnail> Thumbnail;

		// The preview world of the details panel, found on the first update which shows the asset in it
		TSharedPtr<FItemPreviewWorld> PreviewWorld;

		// The view of the details panel, found with PreviewWorld
		TSharedPtr<FItemDetailsView> DetailsView;

		// The view of PreviewWorld, while the preview area shows it
		TSharedPtr<SItemPreviewViewport> Viewport;

		// The timer of the content update of the next frame, while one is pending
		TSharedPtr<FActiveTimerHandle> PendingContentUpdate;

		// True from a click on the Load button to the end of the load
		bool bIsLoading = false;

		// The preview mesh of the Skeleton of the loaded asset, which the preview world waits for. Null when it waits for no mesh
		FSoftObjectPath AwaitedPreviewMesh;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemPreviewViewport>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemDetailsPreview>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	// The lines of the details below their header, which scroll. The scroll offset stays when the details panel builds the details
	// again for the same rows
	class SItemDetailsScrollBox final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SItemDetailsScrollBox) {}
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Header)
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Lines)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ChildSlot
			[
				SAssignNew(ScrollBox, SScrollBox)
				+ SScrollBox::Slot()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					InArgs._Header.ToSharedRef()
				]
				+ SScrollBox::Slot()
				[
					InArgs._Lines.ToSharedRef()
				]
			];
			// The details panel holds the details only after it builds them, and the view is in the metadata of the panel, so the scroll
			// offset waits for the first paint of this widget
			RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SItemDetailsScrollBox::TakeScrollOffset));
		}

		virtual ~SItemDetailsScrollBox() override
		{
			if (DetailsView)
			{
				DetailsView->ScrollOffset = ScrollBox->GetScrollOffset();
			}
		}

	private:
		EActiveTimerReturnType TakeScrollOffset(double InCurrentTime, float InDeltaTime)
		{
			DetailsView = FindAncestorMetaData<FItemDetailsView>(*this);
			if (DetailsView)
			{
				if (DetailsView->bShowsSameRows && DetailsView->ScrollOffset)
				{
					ScrollBox->SetScrollOffset(DetailsView->ScrollOffset.GetValue());
				}
				DetailsView->ScrollOffset.Reset();
			}
			return EActiveTimerReturnType::Stop;
		}

		TSharedPtr<SScrollBox> ScrollBox;

		// The view of the details panel, found on the first paint
		TSharedPtr<FItemDetailsView> DetailsView;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemDetailsScrollBox>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	// The preview above the body, the header and the lines, with the buttons below. A layout too short for the body under the full
	// preview, such as a details panel docked below the items, keeps half its height for the body
	class SItemDetailsLayout final : public SPanel
	{
	public:
		SLATE_BEGIN_ARGS(SItemDetailsLayout) {}
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Preview)
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Body)
			SLATE_ARGUMENT(TSharedPtr<SWidget>, Buttons)
		SLATE_END_ARGS()

		SItemDetailsLayout()
			: Children(this)
		{
		}

		void Construct(const FArguments& InArgs)
		{
			Children.Add(InArgs._Preview.ToSharedRef());
			Children.Add(InArgs._Body.ToSharedRef());
			Children.Add(InArgs._Buttons.ToSharedRef());
		}

		virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
		{
			const FVector2f Size = AllottedGeometry.GetLocalSize();
			const float ButtonsHeight = Children.GetChildAt(ButtonsIndex)->GetDesiredSize().Y;
			const float ButtonsSpace = ButtonsHeight > 0.f ? ButtonsHeight + Gap : 0.f;
			const bool bFitsBodyUnderPreview = Size.Y >= PreviewAreaHeight + Gap + MinBodyHeight + ButtonsSpace;
			const float PreviewHeight = bFitsBodyUnderPreview ? PreviewAreaHeight : FMath::Min(PreviewAreaHeight, Size.Y * 0.5f);
			const float BodyY = PreviewHeight + Gap;
			Arrange(AllottedGeometry, ArrangedChildren, PreviewIndex, FVector2f::ZeroVector, FVector2f(Size.X, PreviewHeight));
			Arrange(AllottedGeometry, ArrangedChildren, BodyIndex, FVector2f(0.f, BodyY), FVector2f(Size.X, FMath::Max(Size.Y - BodyY - ButtonsSpace, 0.f)));
			Arrange(AllottedGeometry, ArrangedChildren, ButtonsIndex, FVector2f(0.f, Size.Y - ButtonsHeight), FVector2f(Size.X, ButtonsHeight));
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			const FVector2f PreviewSize = Children.GetChildAt(PreviewIndex)->GetDesiredSize();
			const FVector2f BodySize = Children.GetChildAt(BodyIndex)->GetDesiredSize();
			const FVector2f ButtonsSize = Children.GetChildAt(ButtonsIndex)->GetDesiredSize();
			return FVector2D(
				FMath::Max3(PreviewSize.X, BodySize.X, ButtonsSize.X),
				PreviewSize.Y + Gap + BodySize.Y + (ButtonsSize.Y > 0.f ? ButtonsSize.Y + Gap : 0.f));
		}

		virtual FChildren* GetChildren() override
		{
			return &Children;
		}

	private:
		static constexpr int32 PreviewIndex = 0;
		static constexpr int32 BodyIndex = 1;
		static constexpr int32 ButtonsIndex = 2;
		static constexpr float Gap = 8.f;
		// The height of the header and a few lines
		static constexpr float MinBodyHeight = 96.f;

		void Arrange(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren, int32 Index, const FVector2f& Offset, const FVector2f& ChildSize) const
		{
			const TSharedRef<const SWidget> Child = Children.GetChildAt(Index);
			if (ArrangedChildren.Accepts(Child->GetVisibility()))
			{
				ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(ConstCastSharedRef<SWidget>(Child), Offset, ChildSize));
			}
		}

		TSlotlessChildren<SWidget> Children;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemDetailsLayout>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	// The drag of a line of the details, which a drop on another line moves above or below that line
	class FItemDetailsLineDragDropOp final : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FItemDetailsLineDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FItemDetailsLineDragDropOp> New(FName InLineId, const FText& Label)
		{
			TSharedRef<FItemDetailsLineDragDropOp> Operation = MakeShared<FItemDetailsLineDragDropOp>();
			Operation->LineId = InLineId;
			Operation->DefaultHoverText = Label;
			Operation->CurrentHoverText = Label;
			Operation->Construct();
			return Operation;
		}

		FName LineId;
	};

	// One line of the details: the key on the left and the value on the right, which the mouse drags onto another line
	class SItemDetailsLine final : public SCompoundWidget
	{
	public:
		// Takes the dropped line, and true to move it below this line
		DECLARE_DELEGATE_TwoParams(FOnLineDropped, FName, bool);

		SLATE_BEGIN_ARGS(SItemDetailsLine) {}
			SLATE_ATTRIBUTE(FSlateColor, BackgroundColor)
			SLATE_EVENT(FOnLineDropped, OnLineDropped)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const UE::Editor::ContentBrowser::FItemDetailsProperty& InProperty)
		{
			Property = InProperty;
			OnLineDropped = InArgs._OnLineDropped;
			ChildSlot
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor(InArgs._BackgroundColor)
				.Padding(FMargin(6.f, 3.f))
				.Visibility_Lambda([Value = Property.Value]()
				{
					return Value.Get().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Top)
					.Padding(0.f, 0.f, 12.f, 0.f)
					[
						SNew(STextBlock)
						.Text(Property.Label)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					// The value fills the rest of the line, so it wraps at the width of the line. A wrapped text aligned right gets
					// only its desired width, which comes from its last layout, and can stay too narrow for a short value
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(STextBlock)
						.Text(Property.Value)
						.Justification(ETextJustify::Right)
						.AutoWrapText(true)
						.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
					]
				]
			];
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
			}
			return FReply::Unhandled();
		}

		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			return FReply::Handled().BeginDragDrop(FItemDetailsLineDragDropOp::New(Property.Id, Property.Label));
		}

		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
		{
			const TSharedPtr<FItemDetailsLineDragDropOp> Operation = DragDropEvent.GetOperationAs<FItemDetailsLineDragDropOp>();
			if (!Operation)
			{
				return FReply::Unhandled();
			}
			// The upper half of the line drops above it and the lower half below it, as a row of STableRow
			TOptional<EItemDropZone> NewDropZone;
			if (Operation->LineId != Property.Id)
			{
				const float LocalY = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
				NewDropZone = (LocalY < MyGeometry.GetLocalSize().Y / 2.f) ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
			}
			SetDropZone(NewDropZone);
			return FReply::Handled();
		}

		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
		{
			SetDropZone({});
		}

		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
		{
			const TSharedPtr<FItemDetailsLineDragDropOp> Operation = DragDropEvent.GetOperationAs<FItemDetailsLineDragDropOp>();
			const TOptional<EItemDropZone> DroppedZone = DropZone;
			SetDropZone({});
			if (!Operation)
			{
				return FReply::Unhandled();
			}
			if (DroppedZone)
			{
				OnLineDropped.ExecuteIfBound(Operation->LineId, /*bBelow=*/ DroppedZone.GetValue() == EItemDropZone::BelowItem);
			}
			return FReply::Handled();
		}

		// The drop line above or below this line while a dragged line is over it
		virtual int32 OnPaint(
			const FPaintArgs& Args,
			const FGeometry& AllottedGeometry,
			const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements,
			int32 LayerId,
			const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			LayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
			if (DropZone)
			{
				LayerId = PaintDropLine(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, /*bBelow=*/ DropZone.GetValue() == EItemDropZone::BelowItem);
			}
			return LayerId;
		}

	private:
		void SetDropZone(TOptional<EItemDropZone> NewDropZone)
		{
			if (DropZone != NewDropZone)
			{
				DropZone = NewDropZone;
				Invalidate(EInvalidateWidgetReason::Paint);
			}
		}

		UE::Editor::ContentBrowser::FItemDetailsProperty Property;

		FOnLineDropped OnLineDropped;

		// The half of the line under a dragged line, unset while no dragged line is over it
		TOptional<EItemDropZone> DropZone;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemDetailsLine>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	// The lines of the details of one type of item, in the saved order of the type. The context menu shows and hides each line
	class SItemDetailsLines final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SItemDetailsLines) {}
		SLATE_END_ARGS()

		void Construct(
			const FArguments& InArgs,
			TArray<UE::Editor::ContentBrowser::FItemDetailsProperty> InProperties,
			FName InContentSourceName,
			FName InLayoutType)
		{
			Properties = MoveTemp(InProperties);
			ContentSourceName = InContentSourceName;
			LayoutType = InLayoutType;
			SAssignNew(LinesBox, SVerticalBox);
			ChildSlot
			[
				LinesBox.ToSharedRef()
			];
			RebuildLines();
			// The details of another view can change the lines of the same type
			UNavigableContentViewSettings::Get()->OnDetailsLayoutChanged.AddSP(this, &SItemDetailsLines::OnDetailsLayoutChanged);
		}

		// Opens the menu which shows and hides each line on a right click. The details call it for a click anywhere below the
		// preview area, so the menu stays reachable while no line shows
		FReply HandleMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
		{
			if (MouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
			{
				return FReply::Unhandled();
			}
			FSlateApplication::Get().PushMenu(
				SharedThis(this),
				MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath(),
				MakeContextMenu(),
				MouseEvent.GetScreenSpacePosition(),
				FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
			return FReply::Handled();
		}

	private:
		const FItemDetailsLayout* FindLayout() const
		{
			const FContentSourceDetailsLayouts* Layouts = UNavigableContentViewSettings::Get()->DetailsLayouts.Find(ContentSourceName);
			return Layouts ? Layouts->Layouts.Find(LayoutType) : nullptr;
		}

		bool IsShown(const UE::Editor::ContentBrowser::FItemDetailsProperty& Property) const
		{
			const FItemDetailsLayout* Layout = FindLayout();
			const bool* bShown = Layout ? Layout->ShownLines.Find(Property.Id) : nullptr;
			return bShown ? *bShown : Property.bShownByDefault;
		}

		// Returns the indices of Properties in the saved order of the type, then the lines which the order does not hold
		TArray<int32> GetOrderedIndices() const
		{
			TArray<int32> Indices;
			if (const FItemDetailsLayout* Layout = FindLayout())
			{
				for (const FName LineId : Layout->Order)
				{
					const int32 Index = Properties.IndexOfByPredicate([LineId](const UE::Editor::ContentBrowser::FItemDetailsProperty& Property)
					{
						return Property.Id == LineId;
					});
					if (Index != INDEX_NONE)
					{
						Indices.Add(Index);
					}
				}
			}
			for (int32 Index = 0; Index < Properties.Num(); ++Index)
			{
				Indices.AddUnique(Index);
			}
			return Indices;
		}

		void RebuildLines()
		{
			LinesBox->ClearChildren();
			ShownValues.Reset();
			for (const int32 Index : GetOrderedIndices())
			{
				const UE::Editor::ContentBrowser::FItemDetailsProperty& Property = Properties[Index];
				if (!IsShown(Property))
				{
					continue;
				}
				const int32 ShownIndex = ShownValues.Add(Property.Value);
				LinesBox->AddSlot()
					.AutoHeight()
					[
						SNew(SItemDetailsLine, Property)
						.BackgroundColor(this, &SItemDetailsLines::GetLineColor, ShownIndex)
						.OnLineDropped(this, &SItemDetailsLines::MoveLine, Property.Id)
					];
			}
		}

		// Returns the color of every second visible line, which links a key to its value. A line with an empty value is hidden,
		// and a value can become empty while the details show, so the count runs again on each paint
		FSlateColor GetLineColor(int32 ShownIndex) const
		{
			int32 VisibleIndex = 0;
			for (int32 Index = 0; Index < ShownIndex; ++Index)
			{
				if (!ShownValues[Index].Get().IsEmpty())
				{
					++VisibleIndex;
				}
			}
			return VisibleIndex % 2 == 0 ? FSlateColor(FStyleColors::Recessed) : FSlateColor(FLinearColor::Transparent);
		}

		void MoveLine(FName DroppedLineId, bool bBelow, FName TargetLineId)
		{
			// A line of another layout, dragged from another details panel, stays out of this order
			const bool bIsOwnLine = Properties.ContainsByPredicate([DroppedLineId](const UE::Editor::ContentBrowser::FItemDetailsProperty& Property)
			{
				return Property.Id == DroppedLineId;
			});
			if (DroppedLineId == TargetLineId || !bIsOwnLine)
			{
				return;
			}
			// The saved order also holds the lines of the type which this item does not have, such as the source file of an imported asset
			const FItemDetailsLayout* Layout = FindLayout();
			TArray<FName> Order = Layout ? Layout->Order : TArray<FName>();
			for (const int32 Index : GetOrderedIndices())
			{
				Order.AddUnique(Properties[Index].Id);
			}
			Order.Remove(DroppedLineId);
			Order.Insert(DroppedLineId, FMath::Max(Order.IndexOfByKey(TargetLineId), 0) + (bBelow ? 1 : 0));
			UNavigableContentViewSettings* Settings = UNavigableContentViewSettings::Get();
			Settings->DetailsLayouts.FindOrAdd(ContentSourceName).Layouts.FindOrAdd(LayoutType).Order = MoveTemp(Order);
			Settings->SaveConfig();
			Settings->OnDetailsLayoutChanged.Broadcast(ContentSourceName, LayoutType);
		}

		bool IsShownByIndex(int32 Index) const
		{
			return IsShown(Properties[Index]);
		}

		void ToggleLine(int32 Index)
		{
			UNavigableContentViewSettings* Settings = UNavigableContentViewSettings::Get();
			Settings->DetailsLayouts.FindOrAdd(ContentSourceName).Layouts.FindOrAdd(LayoutType).ShownLines.Add(Properties[Index].Id, !IsShown(Properties[Index]));
			Settings->SaveConfig();
			Settings->OnDetailsLayoutChanged.Broadcast(ContentSourceName, LayoutType);
		}

		void OnDetailsLayoutChanged(FName ChangedContentSourceName, FName ChangedLayoutType)
		{
			if (ChangedContentSourceName == ContentSourceName && ChangedLayoutType == LayoutType)
			{
				RebuildLines();
			}
		}

		TSharedRef<SWidget> MakeContextMenu()
		{
			FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ false, nullptr);
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("ShownLinesSection", "Shown Lines"));
			for (const int32 Index : GetOrderedIndices())
			{
				MenuBuilder.AddMenuEntry(
					Properties[Index].Label,
					LOCTEXT("ToggleLineToolTip", "Show or hide this line in the details of every item of the same type"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSP(this, &SItemDetailsLines::ToggleLine, Index),
						FCanExecuteAction(),
						FIsActionChecked::CreateSP(this, &SItemDetailsLines::IsShownByIndex, Index)),
					NAME_None,
					EUserInterfaceActionType::ToggleButton);
			}
			MenuBuilder.EndSection();
			return MenuBuilder.MakeWidget();
		}

		TArray<UE::Editor::ContentBrowser::FItemDetailsProperty> Properties;

		FName ContentSourceName;

		FName LayoutType;

		TSharedPtr<SVerticalBox> LinesBox;

		// The values of the shown lines, in their order, which GetLineColor reads
		TArray<TAttribute<FText>> ShownValues;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SItemDetailsLines>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	// Returns the buttons of the asset of the details, as the buttons of the asset preview of the Content Browser
	static TSharedRef<SWidget> MakeAssetButtons(const FAssetData& Asset, const FSimpleDelegate& OnOpen)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SButton)
				.Visibility(OnOpen.IsBound() ? EVisibility::Visible : EVisibility::Collapsed)
				.Text(LOCTEXT("OpenAsset", "Open"))
				.ToolTipText(LOCTEXT("OpenAssetToolTip", "Open the asset in its editor"))
				.OnClicked_Lambda([OnOpen]()
				{
					OnOpen.ExecuteIfBound();
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("ReferenceViewer", "Reference Viewer"))
				.ToolTipText(LOCTEXT("ReferenceViewerToolTip", "Show the assets which reference the asset, and the assets which it references"))
				.OnClicked_Lambda([Asset]()
				{
					FEditorDelegates::OnOpenReferenceViewer.Broadcast({ FAssetIdentifier(Asset.PackageName) }, FReferenceViewerParams());
					return FReply::Handled();
				})
			];
	}

	// Returns a header text which wraps from its first frame at the width of its nearest ancestor with a size from the last frame, such
	// as the details panel. An auto-wrapped text takes its width from its own last paint, so a new text lays out one long line for a
	// frame
	static TSharedRef<STextBlock> MakeItemDetailsHeaderText(const TAttribute<FText>& Text)
	{
		const TSharedRef<STextBlock> TextBlock = SNew(STextBlock)
			.Text(Text)
			.AutoWrapText(true)
			.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
		TextBlock->SetWrapTextAt(TAttribute<float>::CreateLambda([WeakTextBlock = TWeakPtr<STextBlock>(TextBlock)]()
		{
			const TSharedPtr<STextBlock> PinnedTextBlock = WeakTextBlock.Pin();
			for (TSharedPtr<SWidget> Ancestor = PinnedTextBlock ? PinnedTextBlock->GetParentWidget() : nullptr; Ancestor; Ancestor = Ancestor->GetParentWidget())
			{
				const float Width = Ancestor->GetTickSpaceGeometry().GetLocalSize().X;
				if (Width > 0.f)
				{
					return Width;
				}
			}
			// No wrap before the first layout of the panel
			return 0.f;
		}));
		return TextBlock;
	}

	TSharedRef<SWidget> MakeItemDetailsButtonsPlaceholder()
	{
		// A bound open delegate, so the placeholder has the Open button
		const TSharedRef<SWidget> Buttons = MakeAssetButtons(FAssetData(), FSimpleDelegate::CreateLambda([]() {}));
		Buttons->SetVisibility(EVisibility::Hidden);
		return Buttons;
	}
}

TSharedRef<SWidget> UE::Editor::ContentBrowser::MakeItemDetailsWidget(FItemDetails Details, const DataStorage::FMetaDataView& Arguments)
{
	using namespace TedsContentBrowser::Private;

	const TSharedRef<STextBlock> NameText = MakeItemDetailsHeaderText(Details.Name);
	NameText->SetFont(FAppStyle::GetFontStyle("HeadingExtraSmall"));
	const TSharedRef<SVerticalBox> Header = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			NameText
		];
	for (const TAttribute<FText>& Subtitle : Details.Subtitles)
	{
		const TSharedRef<STextBlock> SubtitleText = MakeItemDetailsHeaderText(Subtitle);
		SubtitleText->SetColorAndOpacity(FSlateColor::UseSubduedForeground());
		Header->AddSlot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SubtitleText
			];
	}

	const bool bHasAsset = Details.Asset.IsValid();
	// TryGetExact points into the entry, so the entry stays until the last read
	const UE::Editor::DataStorage::FMetaDataEntryView ContentSourceEntry = Arguments.FindGeneric(ItemDetailsContentSourceArgument);
	const FString* const* ContentSourceName = ContentSourceEntry.TryGetExact<const FString*>();
	const TSharedRef<SItemDetailsLines> Lines = SNew(
		SItemDetailsLines,
		MoveTemp(Details.Properties),
		ContentSourceName ? FName(**ContentSourceName) : NAME_None,
		Details.LayoutType);
	return SNew(SItemDetailsLayout)
		.Preview(SNew(SItemDetailsPreview)
			.Asset(Details.Asset)
			.Preview(Details.Preview))
		.Body(SNew(SBorder)
			.BorderImage(FAppStyle::GetNoBrush())
			.Padding(0.f)
			.OnMouseButtonUp(FPointerEventHandler::CreateSP(Lines, &SItemDetailsLines::HandleMouseButtonUp))
			[
				SNew(SItemDetailsScrollBox)
				.Header(Header)
				.Lines(Lines)
			])
		.Buttons(bHasAsset ? MakeAssetButtons(Details.Asset, Details.OnOpen) : SNullWidget::NullWidget);
}

#undef LOCTEXT_NAMESPACE
