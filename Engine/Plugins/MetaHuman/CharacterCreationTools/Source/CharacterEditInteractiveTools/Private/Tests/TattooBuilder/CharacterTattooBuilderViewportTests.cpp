// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Components/SkeletalMeshComponent.h"
#include "ContextObjectStore.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Texture2D.h"
#include "Framework/Commands/InputBindingManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "InputState.h"
#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "DynamicPrimitiveResource.h"
#include "PrimitiveDrawInterface.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "PropertyEditorModule.h"
#include "SceneView.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TextureResource.h"
#include "ToolContextInterfaces.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderGizmo.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderHoverGhost.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportGestures.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportKeys.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

/**
 * ITF viewport tests of the tattoo tool: a test UInteractiveToolsContext runs the real
 * UCharacterTattooBuilderInteractiveTool over a model with a Native grid surface (reference pose, no host component), driven by
 * FInputDeviceState events through the input router. The camera looks down -Z at the grid (z = 0, x/y in [-10, 10] cm) from 100 cm.
 * Render runs through a recording PDI over a family-less view with the same camera.
 */
namespace UE::CharacterEditInteractiveTools::Tattoo::Tests
{
	static const FName FaceSurface = TEXT("Face");
	static const FName PresetId = TEXT("TestPreset");
	static const FIntPoint ViewportSize(512, 512);
	static constexpr float CameraHeight = 100.f;
	static constexpr float CameraFOV = 30.f;

	/** The view-model is the tool's protected state; the test reads it the way the gestures do. */
	struct FTestToolAccess : public UCharacterTattooBuilderInteractiveTool
	{
		static FCharacterTattooBuilderViewModel* GetViewModel(TNotNull<const UCharacterTattooBuilderInteractiveTool*> InTool)
		{
			return ((*InTool).*(&FTestToolAccess::ViewModel)).Get();
		}
	};

	static UTexture2D* MakeTexture(const FColor& InColor, int32 InWidth, int32 InHeight)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(InWidth, InHeight, PF_B8G8R8A8, NAME_None);
		check(Texture);
		Texture->SRGB = true;
		TArray<FColor> Pixels;
		Pixels.Init(InColor, InWidth * InHeight);
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
#if WITH_EDITORONLY_DATA
		Texture->GetPartial<FTextureBuildData>().Source.Init(InWidth, InHeight, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
#endif
		Texture->UpdateResource();
		return Texture;
	}

	/**
	 * Native grid surface data with all derived fields (same layout as the CET test utils' MakeGridSurfaceData without the UV seam):
	 * InCells x InCells squares of InCellCm in the XY plane, centred on the origin, normals +Z, UV0 = .9 x cell / cells.
	 */
	static UCharacterTattooBuilderSurfaceData* MakeGrid(int32 InCells, float InCellCm, const FString& InRevision)
	{
		check(InCells > 0);
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		for (int32 Y = 0; Y <= InCells; ++Y)
		{
			for (int32 X = 0; X <= InCells; ++X)
			{
				Data->Positions.Add(FVector3f((X - InCells * 0.5f) * InCellCm, (Y - InCells * 0.5f) * InCellCm, 0.f));
				Data->Normals.Add(FVector3f(0.f, 0.f, 1.f));
				Data->UV0s.Add(FVector2f(0.9f * X / InCells, 0.9f * Y / InCells));
			}
		}
		auto Vertex = [InCells](int32 InX, int32 InY)
		{
			return InY * (InCells + 1) + InX;
		};
		for (int32 Y = 0; Y < InCells; ++Y)
		{
			for (int32 X = 0; X < InCells; ++X)
			{
				Data->Indices.Append({ Vertex(X, Y), Vertex(X + 1, Y), Vertex(X + 1, Y + 1), Vertex(X, Y), Vertex(X + 1, Y + 1), Vertex(X, Y + 1) });
			}
		}
		const int32 NumTriangles = Data->Indices.Num() / 3;
		// Derived fields: adjacency over shared edges, one component, the grid's outer boundary, identity render maps.
		TMap<TPair<int32, int32>, TArray<TPair<int32, int32>>> Edges;
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 A = Data->Indices[Triangle * 3 + Corner];
				const int32 B = Data->Indices[Triangle * 3 + (Corner + 1) % 3];
				Edges.FindOrAdd(TPair<int32, int32>(FMath::Min(A, B), FMath::Max(A, B))).Emplace(Triangle, Corner);
			}
		}
		Data->Adjacency.Init(INDEX_NONE, NumTriangles * 3);
		Data->AdjacencyCorners.Init(0, NumTriangles * 3);
		Data->TriangleFlags.Init(0, NumTriangles);
		Data->ComponentIds.Init(0, NumTriangles);
		for (const TPair<TPair<int32, int32>, TArray<TPair<int32, int32>>>& Pair : Edges)
		{
			const TArray<TPair<int32, int32>>& Uses = Pair.Value;
			if (Uses.Num() == 1)
			{
				FCharacterTattooBuilderBoundaryEdge& Edge = Data->BoundaryEdges.AddDefaulted_GetRef();
				Edge.Triangle = Uses[0].Key;
				Edge.Corner0 = static_cast<uint8>(Uses[0].Value);
				Edge.Corner1 = static_cast<uint8>((Uses[0].Value + 1) % 3);
				continue;
			}
			for (int32 Side = 0; Side < 2; ++Side)
			{
				const TPair<int32, int32>& Self = Uses[Side];
				const TPair<int32, int32>& Other = Uses[1 - Side];
				const int32 SelfA = Data->Indices[Self.Key * 3 + Self.Value];
				const int32 OtherA = Data->Indices[Other.Key * 3 + Other.Value];
				const uint8 MatchC = static_cast<uint8>(OtherA == SelfA ? Other.Value : (Other.Value + 1) % 3);
				const uint8 MatchC1 = static_cast<uint8>(OtherA == SelfA ? (Other.Value + 1) % 3 : Other.Value);
				Data->Adjacency[Self.Key * 3 + Self.Value] = Other.Key;
				Data->AdjacencyCorners[Self.Key * 3 + Self.Value] = static_cast<uint8>(MatchC | (MatchC1 << 2));
			}
		}
		Data->BoundaryEdges.Sort([](const FCharacterTattooBuilderBoundaryEdge& InLeft, const FCharacterTattooBuilderBoundaryEdge& InRight)
		{
			return InLeft.Triangle != InRight.Triangle ? InLeft.Triangle < InRight.Triangle : InLeft.Corner0 < InRight.Corner0;
		});
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			Data->TriangleIds.Add(Triangle);
		}
		for (int32 VertexIndex = 0; VertexIndex < Data->Positions.Num(); ++VertexIndex)
		{
			Data->RenderVertexIndices.Add(VertexIndex);
		}
		Data->Revision = InRevision;
		Data->TopologyRevision = InRevision + TEXT("-topology");
		Data->GeometryRevision = InRevision + TEXT("-geometry");
		Data->PrototypeRevision = InRevision + TEXT("-offline");
		Data->LayoutRevision = Data->MappingRevision = InRevision;
		return Data;
	}

	/** Camera straight down -Z from CameraHeight (screen right = +Y, screen up = +X). */
	static FViewCameraState MakeCamera()
	{
		FViewCameraState Camera;
		Camera.Position = FVector(0.0, 0.0, CameraHeight);
		Camera.Orientation = FRotator(-90.0, 0.0, 0.0).Quaternion();
		Camera.HorizontalFOVDegrees = CameraFOV;
		Camera.AspectRatio = 1.f;
		Camera.bIsOrthographic = false;
		Camera.DPIScale = 1.0;
		return Camera;
	}

	/** Ray through the centre of InPixel (same model as the editor viewport's FInputDeviceRay). */
	static FRay MakeRay(const FVector2D& InPixel)
	{
		const FViewCameraState Camera = MakeCamera();
		const double NdcX = 2.0 * InPixel.X / ViewportSize.X - 1.0;
		const double NdcY = 1.0 - 2.0 * InPixel.Y / ViewportSize.Y;
		const double TanHalf = FMath::Tan(FMath::DegreesToRadians(double(CameraFOV)) * 0.5);
		return FRay(Camera.Position, (Camera.Forward() + Camera.Right() * (NdcX * TanHalf) + Camera.Up() * (NdcY * TanHalf)).GetSafeNormal(), true);
	}

	/** Pixel of a world point on the grid plane (inverse of MakeRay). */
	static FVector2D PixelOf(const FVector& InWorld)
	{
		const FViewCameraState Camera = MakeCamera();
		const FVector Local = InWorld - Camera.Position;
		const double Depth = FVector::DotProduct(Local, Camera.Forward());
		const double TanHalf = FMath::Tan(FMath::DegreesToRadians(double(CameraFOV)) * 0.5);
		const double NdcX = FVector::DotProduct(Local, Camera.Right()) / (Depth * TanHalf);
		const double NdcY = FVector::DotProduct(Local, Camera.Up()) / (Depth * TanHalf);
		return FVector2D((NdcX + 1.0) * 0.5 * ViewportSize.X, (1.0 - NdcY) * 0.5 * ViewportSize.Y);
	}

	/** A family-less view with the test camera (the gizmo and ghost project through it). */
	static TUniquePtr<FSceneView> MakeView()
	{
		const FViewCameraState Camera = MakeCamera();
		FSceneViewInitOptions Options;
		Options.ViewOrigin = Camera.Position;
		Options.ViewRotationMatrix = FInverseRotationMatrix(Camera.Orientation.Rotator()) * FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		Options.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(CameraFOV * 0.5f), float(ViewportSize.X), float(ViewportSize.Y), 1.f);
		Options.SetViewRectangle(FIntRect(0, 0, ViewportSize.X, ViewportSize.Y));
		return MakeUnique<FSceneView>(Options);
	}

	/** Records lines and meshes (frees the dynamic resources a mesh registers, as the view PDI does). */
	class FRecordingPDI : public FPrimitiveDrawInterface
	{
	public:
		struct FLine
		{
			FVector Start;
			FVector End;
			FLinearColor Color;
			uint8 Group;
			float Thickness;
		};
		explicit FRecordingPDI(const FSceneView* InView)
			: FPrimitiveDrawInterface(InView)
		{
		}
		virtual ~FRecordingPDI() override
		{
			Reset();
		}
		void Reset()
		{
			// The mesh builder already enqueued render commands that write into these resources, and this module can't flush the render
			// thread (no RenderCore dependency): they are kept (a few hundred bytes per ghost draw, tests only) rather than freed early.
			KeptResources.Append(Resources);
			Resources.Reset();
			Lines.Reset();
			Meshes = 0;
		}
		virtual bool IsHitTesting() override
		{
			return false;
		}
		virtual void SetHitProxy(HHitProxy*) override
		{
		}
		virtual void SetHitProxy(FHitProxyId) override
		{
		}
		virtual void RegisterDynamicResource(FDynamicPrimitiveResource* InResource) override
		{
			Resources.Add(InResource);
		}
		virtual void AddReserveLines(uint8, int32, bool, bool) override
		{
		}
		virtual void DrawSprite(const FVector&, float, float, const FTexture*, const FLinearColor&, uint8, float, float, float, float, uint8, float) override
		{
		}
		virtual void DrawLine(const FVector& InStart, const FVector& InEnd, const FLinearColor& InColor, uint8 InGroup, float InThickness, float, bool) override
		{
			Lines.Add({ InStart, InEnd, InColor, InGroup, InThickness });
		}
		virtual void DrawTranslucentLine(const FVector& InStart, const FVector& InEnd, const FLinearColor& InColor, uint8 InGroup, float InThickness, float, bool) override
		{
			Lines.Add({ InStart, InEnd, InColor, InGroup, InThickness });
		}
		virtual void DrawPoint(const FVector&, const FLinearColor&, float, uint8) override
		{
		}
		virtual int32 DrawMesh(const FMeshBatch&) override
		{
			++Meshes;
			return 1;
		}
		TArray<FLine> Lines;
		int32 Meshes = 0;
	private:
		TArray<FDynamicPrimitiveResource*> Resources;
		static inline TArray<FDynamicPrimitiveResource*> KeptResources;
	};

	class FTestRenderAPI : public IToolsContextRenderAPI
	{
	public:
		FTestRenderAPI()
			: View(MakeView()), PDI(View.Get())
		{
		}
		virtual FPrimitiveDrawInterface* GetPrimitiveDrawInterface() override
		{
			return &PDI;
		}
		virtual const FSceneView* GetSceneView() override
		{
			return View.Get();
		}
		virtual FViewCameraState GetCameraState() override
		{
			return MakeCamera();
		}
		virtual EViewInteractionState GetViewInteractionState() override
		{
			return EViewInteractionState::Focused;
		}
		TUniquePtr<FSceneView> View;
		FRecordingPDI PDI;
	};

	class FTestQueries : public IToolsContextQueriesAPI
	{
	public:
		UInteractiveToolsContext* Context = nullptr;
		virtual UWorld* GetCurrentEditingWorld() const override
		{
			return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		}
		virtual void GetCurrentSelectionState(FToolBuilderState& StateOut) const override
		{
			StateOut.ToolManager = Context ? Context->ToolManager.Get() : nullptr;
			StateOut.TargetManager = Context ? Context->TargetManager.Get() : nullptr;
			StateOut.GizmoManager = Context ? Context->GizmoManager.Get() : nullptr;
			StateOut.World = GetCurrentEditingWorld();
		}
		virtual void GetCurrentViewState(FViewCameraState& StateOut) const override
		{
			StateOut = MakeCamera();
		}
		virtual UMaterialInterface* GetStandardMaterial(EStandardToolContextMaterials) const override
		{
			return nullptr;
		}
		virtual FViewport* GetHoveredViewport() const override
		{
			return nullptr;
		}
		virtual FViewport* GetFocusedViewport() const override
		{
			return nullptr;
		}
	};

	class FTestTransactions : public IToolsContextTransactionsAPI
	{
	public:
		FText LastMessage;
		virtual void DisplayMessage(const FText& Message, EToolMessageLevel) override
		{
			LastMessage = Message;
		}
		virtual void PostInvalidation() override
		{
		}
		virtual void BeginUndoTransaction(const FText&) override
		{
		}
		virtual void EndUndoTransaction() override
		{
		}
		virtual void CancelUndoTransaction() override
		{
		}
		virtual void AppendChange(UObject*, TUniquePtr<FToolCommandChange>, const FText&) override
		{
		}
		virtual bool RequestSelectionChange(const FSelectedObjectsChangeList&) override
		{
			return false;
		}
	};

	/** A private transaction buffer (the model's commits are counted in it). */
	class FScopedTransactionBuffer
	{
	public:
		FScopedTransactionBuffer()
		{
			if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
			{
				return;
			}
			OriginalBuffer.Reset(GEditor->Trans.Get());
			TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->SetFlags(RF_Transient);
			TestBuffer->Initialize(16 * 1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
			bInstalled = true;
		}
		~FScopedTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}
		int32 GetQueueLength() const
		{
			return TestBuffer ? TestBuffer->GetQueueLength() : 0;
		}
	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};

	/** The model + a tools context running the tattoo ITF tool. */
	struct FViewportFixture
	{
		TStrongObjectPtr<UTexture2D> Art;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Grid;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Model;
		TStrongObjectPtr<UInteractiveToolsContext> Context;
		TStrongObjectPtr<UCharacterEditToolRegistry> Registry;
		TStrongObjectPtr<UCharacterTattooBuilderInteractiveToolBuilder> Builder;
		FTestQueries Queries;
		FTestTransactions Transactions;
		UCharacterTattooBuilderInteractiveTool* Tool = nullptr;
		FTestRenderAPI RenderAPI;

		explicit FViewportFixture(TFunctionRef<void(TNotNull<UCharacterTattooBuilderConfig*>)> InConfigure = [](TNotNull<UCharacterTattooBuilderConfig*>)
			{
			})
		{
			// 8 x 4 artwork: a placed stamp is preset width x .5 tall (2:1 texture aspect).
			Art.Reset(MakeTexture(FColor::Red, 8, 4));
			Grid.Reset(MakeGrid(4, 5.f, TEXT("viewport-grid")));
			Config.Reset(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
			FCharacterTattooBuilderSurfaceConfig& Face = Config->Surfaces.AddDefaulted_GetRef();
			Face.Name = FaceSurface;
			Face.DisplayName = FText::FromString(TEXT("Face"));
			Face.MeshName = TEXT("Face");
			Face.UVMode = ECharacterTattooBuilderUVMode::Native;
			Face.SurfaceData.Add(NAME_None, Grid.Get());
			Config->Tags.Add({ TEXT("Tattoo"), FText::FromString(TEXT("Tattoo")) });
			FCharacterTattooBuilderPreset& Preset = Config->Presets.AddDefaulted_GetRef();
			Preset.Name = PresetId;
			Preset.DisplayName = FText::FromString(TEXT("Test Preset"));
			Preset.Tags = { TEXT("Tattoo") };
			Preset.Texture = Art.Get();
			Preset.DefaultKind = ECharacterTattooBuilderLayerKind::Stamp;
			Preset.DefaultStampWidthCm = 6.f;
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
			// The viewport checks assume the CPU projection (patches ready on the game thread); the config default is GPU now.
			Config->Quality.StampProjection = TEXT("CPU");
			InConfigure(Config.Get());

			Model.Reset(NewObject<UCharacterEditTattooBuilderTool>());
			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.ToolName = TEXT("TattooBuilder");
			Model->Initialize(Params);

			Context.Reset(NewObject<UInteractiveToolsContext>());
			Queries.Context = Context.Get();
			Context->Initialize(&Queries, &Transactions);
			Registry.Reset(NewObject<UCharacterEditToolRegistry>());
			Registry->Register(Model.Get());
			Context->ContextObjectStore->AddContextObject(Registry.Get());
			Builder.Reset(NewObject<UCharacterTattooBuilderInteractiveToolBuilder>());
			Builder->ToolName = TEXT("TattooBuilder");
			Context->ToolManager->RegisterToolType(TEXT("TattooBuilderViewportTest"), Builder.Get());
			Context->ToolManager->SelectActiveToolType(EToolSide::Left, TEXT("TattooBuilderViewportTest"));
			Context->ToolManager->ActivateTool(EToolSide::Left);
			Tool = Cast<UCharacterTattooBuilderInteractiveTool>(Context->ToolManager->GetActiveTool(EToolSide::Left));
		}

		~FViewportFixture()
		{
			if (Context.IsValid())
			{
				Context->ToolManager->DeactivateTool(EToolSide::Left, EToolShutdownType::Completed);
				Context->Shutdown();
			}
			if (Model.IsValid())
			{
				Model->Shutdown();
			}
		}

		FCharacterTattooBuilderViewModel* GetViewModel() const
		{
			return Tool ? FTestToolAccess::GetViewModel(Tool) : nullptr;
		}

		void Arm(bool bInArmed = true) const
		{
			if (FCharacterTattooBuilderViewModel* ViewModel = GetViewModel())
			{
				ViewModel->SetPlacementMode(bInArmed ? FCharacterTattooBuilderViewModel::EPlacementMode::Viewport : FCharacterTattooBuilderViewModel::EPlacementMode::UV);
				ViewModel->SetArmedArtwork(bInArmed ? Art.Get() : nullptr, bInArmed ? PresetId : NAME_None);
			}
		}

		static FInputDeviceState Mouse(const FVector2D& InPixel, bool bInPressed, bool bInDown, bool bInReleased, bool bInShift = false)
		{
			FInputDeviceState State;
			State.InputDevice = EInputDevices::Mouse;
			State.SetModifierKeyStates(bInShift, false, false, false);
			State.Mouse.Position2D = InPixel;
			State.Mouse.WorldRay = MakeRay(InPixel);
			State.Mouse.Left.SetStates(bInPressed, bInDown, bInReleased);
			return State;
		}

		void Hover(const FVector2D& InPixel) const
		{
			Context->InputRouter->PostHoverInputEvent(Mouse(InPixel, false, false, false));
		}
		bool Press(const FVector2D& InPixel, bool bInShift = false) const
		{
			return Context->InputRouter->PostInputEvent(Mouse(InPixel, true, true, false, bInShift));
		}
		void Drag(const FVector2D& InPixel, bool bInShift = false) const
		{
			Context->InputRouter->PostInputEvent(Mouse(InPixel, false, true, false, bInShift));
		}
		void Release(const FVector2D& InPixel) const
		{
			Context->InputRouter->PostInputEvent(Mouse(InPixel, false, false, true));
		}
		void Click(const FVector2D& InPixel) const
		{
			Press(InPixel);
			Release(InPixel);
		}

		bool Key(const FInputChord& InChord, bool bInRightMouseDown = false) const
		{
			FInputDeviceState Down;
			Down.InputDevice = EInputDevices::Keyboard;
			Down.SetModifierKeyStates(InChord.bShift, InChord.bAlt, InChord.bCtrl, InChord.bCmd);
			Down.Keyboard.ActiveKey.Button = InChord.Key;
			Down.Keyboard.ActiveKey.SetStates(true, true, false);
			Down.Mouse.Right.bDown = bInRightMouseDown;
			const bool bHandled = Context->InputRouter->PostInputEvent(Down);
			FInputDeviceState Up = Down;
			Up.Keyboard.ActiveKey.SetStates(false, false, true);
			Context->InputRouter->PostInputEvent(Up);
			return bHandled;
		}

		/** Ticks the model and the tools context until InDone or InSeconds (projections land on the game thread in Tick). */
		bool TickUntil(TFunctionRef<bool()> InDone, double InSeconds = 5.0) const
		{
			const double End = FPlatformTime::Seconds() + InSeconds;
			do
			{
				Model->Tick(0.016f);
				Context->ToolManager->Tick(0.016f);
				if (InDone())
				{
					return true;
				}
				FPlatformProcess::Sleep(0.002f);
			} while (FPlatformTime::Seconds() < End);
			return InDone();
		}

		/** One editor frame: draw (the tool caches the view), tick (hover sample, gizmo-centre gate), draw again (recorded). */
		void Render()
		{
			Tool->Render(&RenderAPI);
			Context->ToolManager->Tick(0.016f);
			RenderAPI.PDI.Reset();
			Tool->Render(&RenderAPI);
		}

		TArray<FCharacterTattooBuilderLayer> Stamps() const
		{
			return Model->GetLayers().FilterByPredicate([](const FCharacterTattooBuilderLayer& InLayer)
				{
					return InLayer.Kind == ECharacterTattooBuilderLayerKind::Stamp;
				});
		}
	};

	/** Writes a CSV (header + rows) to the baseline folder (-TSBaselineDir) or the project's Saved/Automation. */
	static void WriteCsv(const FString& InName, const FString& InText)
	{
		FString Directory;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Directory))
		{
			Directory = FPaths::ProjectSavedDir() / TEXT("Automation");
		}
		IFileManager::Get().MakeDirectory(*Directory, true);
		FFileHelper::SaveStringToFile(InText, *(Directory / InName));
	}

	/**
	 * The model and the picker work on the test grid: TraceSkin through the grid centre hits and MakeAnchorFromHit works.
	 * A failure is an error (the dependent checks are then skipped).
	 */
	static bool RequireViewportModel(FAutomationTestBase& InTest, const FViewportFixture& InFixture)
	{
		if (!InTest.TestNotNull(TEXT("The ITF tool runs"), InFixture.Tool) || !InTest.TestNotNull(TEXT("The view-model exists"), InFixture.GetViewModel()))
		{
			return false;
		}
		const FRay Ray = MakeRay(FVector2D(ViewportSize) * 0.5);
		const FCharacterTattooBuilderSurfaceHit Hit = InFixture.Model->TraceSkin(Ray.Origin, Ray.Direction);
		const FString TraceError = InFixture.Model->GetLastError().ToString();
		if (!InTest.TestTrue(FString::Printf(TEXT("TraceSkin hits the grid centre (%s; last error '%s')"),
			InFixture.Model->GetPicker() ? TEXT("picker") : TEXT("no picker"), *TraceError), Hit.bHit))
		{
			return false;
		}
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		const bool bAnchor = InFixture.Model->MakeAnchorFromHit(Hit, false, Anchor, Error);
		return InTest.TestTrue(FString::Printf(TEXT("MakeAnchorFromHit on the grid hit ('%s')"), *Error.ToString()), bAnchor);
	}

	static const FVector2D CenterPixel = FVector2D(ViewportSize) * 0.5;

	/** The commands registered by CharacterEditToolsEditor (TCommands<>::Get() is per module; the binding context is the instance). */
	static const FCharacterTattooBuilderCommands* GetTattooCommands()
	{
		const TSharedPtr<FBindingContext> Context = FInputBindingManager::Get().GetContextByName(FCharacterTattooBuilderCommands::ContextName);
		return static_cast<const FCharacterTattooBuilderCommands*>(Context.Get());
	}
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportCommandsTest, "CharacterCreationTools.TattooBuilder.Viewport.Commands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportCommandsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	const FCharacterTattooBuilderCommands* TattooCommands = GetTattooCommands();
	if (!TestNotNull(TEXT("Commands registered"), TattooCommands))
	{
		return false;
	}
	const FCharacterTattooBuilderCommands& Commands = *TattooCommands;
	const FInputChord GrowChord = Commands.GrowLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord RotateChord = Commands.RotateLayerLeft->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord CancelChord = Commands.CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FKey GrowKey = GrowChord.Key;
	const FKey RotateKey = RotateChord.Key;
	const FKey CancelKey = CancelChord.Key;
	TArray<FKey> Keys = FCharacterTattooBuilderViewportKeys::GetCommandKeys();
	TestTrue(TEXT("The key set holds the Grow chord's key"), Keys.Contains(GrowKey));
	TestTrue(TEXT("The key set holds the RotateLeft chord's key"), Keys.Contains(RotateKey));
	TestTrue(TEXT("The key set holds the CancelGesture chord's key"), Keys.Contains(CancelKey));
	TestFalse(TEXT("Commands without a chord add no key"), Keys.Contains(FKey()));

	FViewportFixture Fixture;
	if (!TestNotNull(TEXT("The ITF tool runs"), Fixture.Tool))
	{
		return false;
	}
	FCharacterTattooBuilderLayer Layer;
	Layer.Id = FGuid::NewGuid();
	Layer.Name = TEXT("UV");
	Layer.Artwork = Fixture.Art.Get();
	Layer.UV.Surface = FaceSurface;
	Layer.UV.Center = FVector2D(0.5, 0.5);
	Layer.UV.Size = FVector2D(0.2, 0.1);
	FText Error;
	FCharacterTattooBuilderState State;
	State.Layers.Add(Layer);
	if (!TestTrue(TEXT("Seed a UV layer"), Fixture.Model->SetState(State, Error)))
	{
		return false;
	}

	// Nothing selected: the chord is not taken (the editor keeps W for its own gizmo mode).
	TestFalse(TEXT("Grow is not captured without a selection"), Fixture.Key(GrowChord));
	TestTrue(TEXT("Select"), Fixture.Model->SetSelectedLayer(Layer.Id, Error));

	auto GetSize = [&Fixture, &Layer]()
	{
		FCharacterTattooBuilderLayer Current;
		Fixture.Model->GetLayer(Layer.Id, Current);
		return Current.UV.Size;
	};
	auto GetRotation = [&Fixture, &Layer]()
	{
		FCharacterTattooBuilderLayer Current;
		Fixture.Model->GetLayer(Layer.Id, Current);
		return Current.UV.RotationDegrees;
	};
	FCharacterTattooBuilderViewModel* ViewModel = Fixture.GetViewModel();
	ViewModel->ReportError(FText::GetEmpty());
	TestFalse(TEXT("Grow is not captured while the camera fly button is held"), Fixture.Key(GrowChord, /*bInRightMouseDown*/ true));
	TestTrue(TEXT("Grow is captured with a selection"), Fixture.Key(GrowChord));
	{
		const float Factor = Fixture.Config->Viewport.KeyboardResizeFactor;
		TestTrue(*FString::Printf(TEXT("Grow scales by Viewport.KeyboardResizeFactor (last error '%s')"), *ViewModel->GetLastError().ToString()),
			GetSize().Equals(Layer.UV.Size * Factor, 1.e-4));
		Fixture.Key(RotateChord);
		// A turns a UV layer left on the canvas; UV rotation is clockwise, so the rotation decreases.
		TestEqual(TEXT("RotateLeft on a UV layer subtracts Viewport.KeyboardRotateDegrees"), GetRotation(),
			Layer.UV.RotationDegrees - Fixture.Config->Viewport.KeyboardRotateDegrees, 1.e-3f);
	}

	// Remap Grow to an unused Tattoo Builder chord: the key set and input use the active binding.
	const FInputChord GrowDefault = Commands.GrowLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	ON_SCOPE_EXIT
	{
		Commands.GrowLayer->SetActiveChord(GrowDefault, EMultipleKeyBindingIndex::Primary);
	};
	const FKey CandidateKeys[] = { EKeys::F12, EKeys::F11, EKeys::F10, EKeys::F9, EKeys::F8, EKeys::F7,
		EKeys::F6, EKeys::F5, EKeys::F4, EKeys::F3, EKeys::F2, EKeys::F1 };
	FInputChord NewChord;
	bool bFoundUnusedChord = false;
	for (const FKey& CandidateKey : CandidateKeys)
	{
		// A different key, so the key set must drop the old one (the set holds keys, not chords).
		if (CandidateKey == GrowKey)
		{
			continue;
		}
		for (int32 ModifierMask = 0; ModifierMask < 16; ++ModifierMask)
		{
			const FInputChord CandidateChord(CandidateKey, (ModifierMask & 1) != 0, (ModifierMask & 2) != 0,
				(ModifierMask & 4) != 0, (ModifierMask & 8) != 0);
			if (!FInputBindingManager::Get().FindCommandInContext(FCharacterTattooBuilderCommands::ContextName, CandidateChord, false).IsValid())
			{
				NewChord = CandidateChord;
				bFoundUnusedChord = true;
				break;
			}
		}
		if (bFoundUnusedChord)
		{
			break;
		}
	}
	if (!TestTrue(TEXT("An unused Tattoo Builder command chord is available"), bFoundUnusedChord))
	{
		return false;
	}
	Commands.GrowLayer->SetActiveChord(NewChord, EMultipleKeyBindingIndex::Primary);
	Keys = FCharacterTattooBuilderViewportKeys::GetCommandKeys();
	TestTrue(TEXT("The remapped key is in the key set"), Keys.Contains(NewChord.Key));
	TestFalse(TEXT("The old key left the key set"), Keys.Contains(GrowKey));
	const FVector2D SizeBefore = GetSize();
	ViewModel->ReportError(FText::GetEmpty());
	TestFalse(TEXT("The old Grow chord is not captured after the remap"), Fixture.Key(GrowChord));
	TestTrue(TEXT("The old chord changes nothing"), GetSize().Equals(SizeBefore, 1.e-6) && ViewModel->GetLastError().IsEmpty());
	TestTrue(TEXT("The remapped chord is captured"), Fixture.Key(NewChord));
	TestTrue(TEXT("The remapped chord grows"), GetSize().Equals(SizeBefore * Fixture.Config->Viewport.KeyboardResizeFactor, 1.e-4));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportEscapeTest, "CharacterCreationTools.TattooBuilder.Viewport.Escape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportEscapeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	FScopedTransactionBuffer Transactions;
	FViewportFixture Fixture;
	if (!TestNotNull(TEXT("The ITF tool runs"), Fixture.Tool))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Commands registered"), GetTattooCommands()))
	{
		return false;
	}
	const FInputChord CancelChord = GetTattooCommands()->CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	FCharacterTattooBuilderViewModel* ViewModel = Fixture.GetViewModel();

	// Armed artwork: Esc disarms and returns to UV placement.
	Fixture.Arm();
	TestTrue(TEXT("Armed"), ViewModel->GetArmedArtwork() == Fixture.Art.Get());
	TestTrue(TEXT("Esc is captured while armed"), Fixture.Key(CancelChord));
	TestNull(TEXT("Esc disarms"), ViewModel->GetArmedArtwork());
	TestTrue(TEXT("Esc returns to UV placement"), ViewModel->GetPlacementMode() == FCharacterTattooBuilderViewModel::EPlacementMode::UV);

	// Else the selection is cleared.
	FCharacterTattooBuilderLayer Layer;
	Layer.Id = FGuid::NewGuid();
	Layer.Artwork = Fixture.Art.Get();
	Layer.UV.Surface = FaceSurface;
	FCharacterTattooBuilderState State;
	State.Layers.Add(Layer);
	FText Error;
	TestTrue(TEXT("Seed"), Fixture.Model->SetState(State, Error) && Fixture.Model->SetSelectedLayer(Layer.Id, Error));
	TestTrue(TEXT("Esc is captured with a selection"), Fixture.Key(CancelChord));
	TestFalse(TEXT("Esc clears the selection"), Fixture.Model->GetSelectedLayer().IsValid());
	TestFalse(TEXT("Esc with nothing to cancel is left to the editor"), Fixture.Key(CancelChord));

	// A live gesture: Esc restores the press snapshot with no undo entry.
	if (!RequireViewportModel(*this, Fixture))
	{
		return true;
	}
	Fixture.Arm();
	Fixture.Click(CenterPixel);
	const TArray<FCharacterTattooBuilderLayer> Stamps = Fixture.Stamps();
	if (!TestEqual(TEXT("A click placed a stamp"), Stamps.Num(), 1))
	{
		return false;
	}
	Fixture.Arm(false);
	const FCharacterTattooBuilderLayer Before = Stamps[0];
	const int32 Undo = Transactions.GetQueueLength();
	Fixture.Render();
	TestTrue(TEXT("Press on the stamp"), Fixture.Press(CenterPixel));
	Fixture.Drag(CenterPixel + FVector2D(40.0, 0.0));
	Fixture.Drag(CenterPixel + FVector2D(60.0, 0.0));
	TestTrue(TEXT("Esc is captured during the drag"), Fixture.Key(CancelChord));
	Fixture.Release(CenterPixel + FVector2D(60.0, 0.0));
	FCharacterTattooBuilderLayer After;
	Fixture.Model->GetLayer(Before.Id, After);
	TestTrue(TEXT("Esc restores the stamp"), After == Before);
	TestFalse(TEXT("No uncommitted preview stays"), Fixture.Model->HasUncommittedChanges());
	TestEqual(TEXT("Esc adds no undo entry"), Transactions.GetQueueLength(), Undo);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportClickToPlaceTest, "CharacterCreationTools.TattooBuilder.Viewport.ClickToPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportClickToPlaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	FScopedTransactionBuffer Transactions;
	FViewportFixture Fixture;
	if (!RequireViewportModel(*this, Fixture))
	{
		return true;
	}
	FCharacterTattooBuilderViewModel* ViewModel = Fixture.GetViewModel();

	// Not armed: a click on bare visible skin is the tool's (it clears the selection) and places nothing.
	TestTrue(TEXT("An unarmed press on visible skin is captured"), Fixture.Press(CenterPixel));
	Fixture.Release(CenterPixel);
	TestEqual(TEXT("No stamp without armed artwork"), Fixture.Stamps().Num(), 0);
	TestFalse(TEXT("Hover does not start off the skin"), Fixture.Tool->BeginHoverSequenceHitTest(FInputDeviceRay(MakeRay(FVector2D(10.0, 10.0)), FVector2D(10.0, 10.0))).bHit);
	TestTrue(TEXT("Hover starts on visible skin"), Fixture.Tool->BeginHoverSequenceHitTest(FInputDeviceRay(MakeRay(CenterPixel), CenterPixel)).bHit);

	Fixture.Arm();
	// Off the grid: nothing to place on.
	TestFalse(TEXT("A click off the skin is not captured"), Fixture.Press(FVector2D(10.0, 10.0)));
	Fixture.Release(FVector2D(10.0, 10.0));
	TestEqual(TEXT("No stamp off the skin"), Fixture.Stamps().Num(), 0);

	// A press/release further apart than ClickMoveTolerancePixels is not a click.
	TestTrue(TEXT("An armed press on skin is captured"), Fixture.Press(CenterPixel));
	Fixture.Drag(CenterPixel + FVector2D(Fixture.Config->Viewport.ClickMoveTolerancePixels + 4.0, 0.0));
	Fixture.Release(CenterPixel + FVector2D(Fixture.Config->Viewport.ClickMoveTolerancePixels + 4.0, 0.0));
	TestEqual(TEXT("A drag past the click tolerance places nothing"), Fixture.Stamps().Num(), 0);

	// A click (within tolerance) places one stamp, selected, one undo entry; the artwork stays armed.
	const int32 Undo = Transactions.GetQueueLength();
	const double Start = FPlatformTime::Seconds();
	Fixture.Press(CenterPixel);
	Fixture.Release(CenterPixel + FVector2D(Fixture.Config->Viewport.ClickMoveTolerancePixels - 1.0, 0.0));
	const double CommitMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	TArray<FCharacterTattooBuilderLayer> Stamps = Fixture.Stamps();
	if (!TestEqual(TEXT("A click places a stamp"), Stamps.Num(), 1))
	{
		return false;
	}
	const FCharacterTattooBuilderLayer& Stamp = Stamps[0];
	TestEqual(TEXT("The stamp is selected"), Fixture.Model->GetSelectedLayer(), Stamp.Id);
	TestEqual(TEXT("One undo entry"), Transactions.GetQueueLength(), Undo + 1);
	TestTrue(TEXT("The artwork stays armed (repeated stamping)"), ViewModel->GetArmedArtwork() == Fixture.Art.Get());
	TestTrue(TEXT("Stamp artwork"), Stamp.Artwork == Fixture.Art.Get());
	TestEqual(TEXT("Anchor surface"), Stamp.Stamp.Anchor.Surface, FaceSurface);
	TestTrue(FString::Printf(TEXT("Width = preset width, height = width x texture aspect (6 x 3 cm; got %s)"), *Stamp.Stamp.SizeCm.ToString()), Stamp.Stamp.SizeCm.Equals(FVector2D(6.0, 3.0), 1.e-4));
	TestEqual(TEXT("Depth by the rule"), Stamp.Stamp.DepthCm, FMath::Clamp(6.f * Fixture.Config->Limits.DepthRatio, Fixture.Config->Limits.DepthClampCm.X, Fixture.Config->Limits.DepthClampCm.Y), 1.e-4f);
	TestTrue(TEXT("The anchor normal faces the camera"), Stamp.Stamp.Anchor.Normal.Z > 0.9);

	// Clicking again stamps again with a new id.
	Fixture.Click(PixelOf(FVector(4.0, 4.0, 0.0)));
	Stamps = Fixture.Stamps();
	TestEqual(TEXT("A second click places a second stamp"), Stamps.Num(), 2);
	TestTrue(TEXT("Unique ids"), Stamps.Num() == 2 && Stamps[0].Id != Stamps[1].Id);
	TestEqual(TEXT("Two undo entries"), Transactions.GetQueueLength(), Undo + 2);

	WriteCsv(TEXT("viewport_commit.csv"), FString::Printf(TEXT("operation,ms,target_ms\nclick_to_place,%.3f,30\n"), CommitMs));
	AddInfo(FString::Printf(TEXT("Click to place: %.2f ms press->state change (Plan 4 target 30 ms)."), CommitMs));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportSelectDragTest, "CharacterCreationTools.TattooBuilder.Viewport.SelectDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportSelectDragTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	FScopedTransactionBuffer Transactions;
	FViewportFixture Fixture;
	if (!RequireViewportModel(*this, Fixture))
	{
		return true;
	}
	Fixture.Arm();
	Fixture.Click(CenterPixel);
	Fixture.Arm(false);
	const TArray<FCharacterTattooBuilderLayer> Stamps = Fixture.Stamps();
	if (!TestEqual(TEXT("Placed"), Stamps.Num(), 1))
	{
		return false;
	}
	const FCharacterTattooBuilderLayer Before = Stamps[0];
	FText Error;
	Fixture.Model->SetSelectedLayer(FGuid(), Error);

	// Click on its selection point selects it (12 px radius).
	Fixture.Render();
	TestTrue(TEXT("Press near the selection point is captured"), Fixture.Press(CenterPixel + FVector2D(6.0, 0.0)));
	Fixture.Release(CenterPixel + FVector2D(6.0, 0.0));
	TestEqual(TEXT("The selection point selects the stamp"), Fixture.Model->GetSelectedLayer(), Before.Id);
	FCharacterTattooBuilderLayer Current;
	Fixture.Model->GetLayer(Before.Id, Current);
	TestTrue(TEXT("A click does not move it"), Current == Before);

	// A drag shorter than DragStartPixels does not move.
	const int32 Undo = Transactions.GetQueueLength();
	Fixture.Render();
	Fixture.Press(CenterPixel);
	Fixture.Drag(CenterPixel + FVector2D(Fixture.Config->Viewport.DragStartPixels - 1.0, 0.0));
	Fixture.Release(CenterPixel + FVector2D(Fixture.Config->Viewport.DragStartPixels - 1.0, 0.0));
	Fixture.Model->GetLayer(Before.Id, Current);
	TestTrue(TEXT("Below DragStartPixels nothing moves"), Current == Before);
	TestEqual(TEXT("... and nothing is committed"), Transactions.GetQueueLength(), Undo);

	// Drag along the skin: each sample re-picks; off-skin samples are ignored; release commits once.
	const FVector2D Target = PixelOf(FVector(0.0, 5.0, 0.0));
	Fixture.Render();
	Fixture.Press(CenterPixel);
	TArray<double> SampleMs;
	for (int32 Step = 1; Step <= 10; ++Step)
	{
		const double Start = FPlatformTime::Seconds();
		Fixture.Drag(FMath::Lerp(CenterPixel, Target, Step / 10.0));
		Fixture.Model->Tick(0.016f);
		SampleMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
	}
	Fixture.Model->GetLayer(Before.Id, Current);
	// Drain the picker before capturing AtTarget: with the GPU picker, PickLatest returns the newest finished readback, which can
	// answer an earlier ray of the drag. Repeat the target sample until the stamp sits on the blocking pick of the target ray.
	const FRay TargetRay = MakeRay(Target);
	const FCharacterTattooBuilderSurfaceHit TargetHit = Fixture.Model->TraceSkin(TargetRay.Origin, TargetRay.Direction);
	auto IsAtTargetHit = [&TargetHit](const FCharacterTattooBuilderLayer& InLayer)
	{
		return TargetHit.bHit && InLayer.Stamp.Anchor.Surface == TargetHit.Surface && InLayer.Stamp.Anchor.Triangle == TargetHit.Triangle
			&& InLayer.Stamp.Anchor.Barycentric.Equals(TargetHit.Barycentric, 1.e-3);
	};
	for (int32 Pass = 0; Pass < 200 && !IsAtTargetHit(Current); ++Pass)
	{
		FlushRenderingCommands();
		FPlatformProcess::Sleep(0.001f);
		Fixture.Drag(Target);
		Fixture.Model->Tick(0.016f);
		Fixture.Model->GetLayer(Before.Id, Current);
	}
	TestTrue(TEXT("The drag reaches the target once the picker is drained"), IsAtTargetHit(Current));
	const FCharacterTattooBuilderLayer AtTarget = Current;
	Fixture.Drag(FVector2D(5.0, 5.0));   // off the grid: ignored
	Fixture.Model->GetLayer(Before.Id, Current);
	TestTrue(TEXT("An off-skin sample is ignored"), Current == AtTarget);
	// Back towards the start without waiting (answers stay in flight), then off the skin: an answer that arrives after the cursor
	// left the skin (an earlier, on-skin ray) must not move the stamp.
	for (int32 Step = 1; Step <= 3; ++Step)
	{
		Fixture.Drag(FMath::Lerp(Target, CenterPixel, Step / 4.0));
	}
	Fixture.Model->GetLayer(Before.Id, Current);
	const FCharacterTattooBuilderLayer AtExit = Current;
	bool bStayed = true;
	for (int32 Pass = 0; Pass < 10; ++Pass)
	{
		FlushRenderingCommands();
		FPlatformProcess::Sleep(0.001f);
		Fixture.Drag(FVector2D(5.0, 5.0));
		Fixture.Model->Tick(0.016f);
		Fixture.Model->GetLayer(Before.Id, Current);
		bStayed &= Current == AtExit;
	}
	TestTrue(TEXT("Once the cursor is off the skin, in-flight picks of earlier rays do not move the stamp"), bStayed);
	Fixture.Release(FVector2D(5.0, 5.0));
	Fixture.Model->GetLayer(Before.Id, Current);
	TestTrue(TEXT("The anchor moved"), Current.Stamp.Anchor.Triangle != Before.Stamp.Anchor.Triangle || !Current.Stamp.Anchor.Barycentric.Equals(Before.Stamp.Anchor.Barycentric, 1.e-6));
	TestTrue(TEXT("Size and rotation kept"), Current.Stamp.SizeCm.Equals(Before.Stamp.SizeCm, 1.e-6) && FMath::IsNearlyEqual(Current.Stamp.RotationDegrees, Before.Stamp.RotationDegrees, 1.e-4f));
	TestEqual(TEXT("One undo entry for the move"), Transactions.GetQueueLength(), Undo + 1);
	TestFalse(TEXT("Committed"), Fixture.Model->HasUncommittedChanges());

	double Sum = 0.0;
	double Max = 0.0;
	for (const double Ms : SampleMs)
	{
		Sum += Ms;
		Max = FMath::Max(Max, Ms);
	}
	const double Mean = SampleMs.IsEmpty() ? 0.0 : Sum / SampleMs.Num();
	WriteCsv(TEXT("viewport_drag.csv"), FString::Printf(TEXT("operation,samples,mean_ms,max_ms,fps_equivalent,target_fps\ndrag_sample,%d,%.3f,%.3f,%.1f,30\n"),
		SampleMs.Num(), Mean, Max, Mean > 0.0 ? 1000.0 / Mean : 0.0));
	AddInfo(FString::Printf(TEXT("Drag: %.3f ms mean, %.3f ms max per sample (target >= 30 fps = 33 ms)."), Mean, Max));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportGizmoTest, "CharacterCreationTools.TattooBuilder.Viewport.Gizmo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportGizmoTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	FScopedTransactionBuffer Transactions;
	FViewportFixture Fixture([](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
		{
			InConfig->Viewport.GizmoFrameColor = FLinearColor(0.1f, 0.2f, 0.3f);
		});
	if (!RequireViewportModel(*this, Fixture))
	{
		return true;
	}
	Fixture.Arm();
	Fixture.Click(CenterPixel);
	Fixture.Arm(false);
	const TArray<FCharacterTattooBuilderLayer> Stamps = Fixture.Stamps();
	if (!TestEqual(TEXT("Placed"), Stamps.Num(), 1))
	{
		return false;
	}
	const FCharacterTattooBuilderLayer Before = Stamps[0];

	// Drawing: frame (4) + rotate stem in SDPG_Foreground with the configured colour and thickness.
	Fixture.Render();
	const TArray<FRecordingPDI::FLine>& Lines = Fixture.RenderAPI.PDI.Lines;
	TestEqual(TEXT("Frame + stem lines"), Lines.Num(), 5);
	for (const FRecordingPDI::FLine& Line : Lines)
	{
		TestEqual(TEXT("Foreground"), Line.Group, uint8(SDPG_Foreground));
		TestEqual(TEXT("Line thickness from config"), Line.Thickness, Fixture.Config->Viewport.GizmoLineThickness, 1.e-4f);
		TestTrue(TEXT("Lifted by GizmoSurfaceOffsetCm"), FMath::IsNearlyEqual(Line.Start.Z, double(Fixture.Config->Viewport.GizmoSurfaceOffsetCm), 1.e-3));
	}
	if (Lines.Num() > 0)
	{
		TestTrue(TEXT("Frame colour from config"), Lines[0].Color.Equals(FLinearColor(0.1f, 0.2f, 0.3f), 1.e-4f));
		// Frame corners: the stamp is 6 x 3 cm around the origin.
		const double Width = FVector::Dist(Lines[0].Start, Lines[0].End);
		TestTrue(TEXT("Frame width = stamp width"), FMath::IsNearlyEqual(Width, Before.Stamp.SizeCm.X, 1.e-3) || FMath::IsNearlyEqual(Width, Before.Stamp.SizeCm.Y, 1.e-3));
	}

	// Rotate handle at (.5, -.18) of the box: above the centre by .68 x height along the stamp's up.
	const FVector StemUp = Lines.Num() == 5 ? (Lines[4].End - Lines[4].Start).GetSafeNormal2D() : FVector::ZeroVector;
	const FVector RotateWorld = StemUp * (0.68 * Before.Stamp.SizeCm.Y);
	const FVector2D RotatePixel = PixelOf(RotateWorld);
	TestTrue(TEXT("Press on the rotate handle is captured"), Fixture.Press(RotatePixel));
	// Quarter turn around the centre on screen.
	const FVector2D Offset = RotatePixel - CenterPixel;
	const FVector2D Quarter = CenterPixel + FVector2D(-Offset.Y, Offset.X);
	Fixture.Drag(FMath::Lerp(RotatePixel, Quarter, 0.5));
	Fixture.Drag(Quarter);
	Fixture.Release(Quarter);
	FCharacterTattooBuilderLayer Current;
	Fixture.Model->GetLayer(Before.Id, Current);
	TestEqual(TEXT("A quarter turn rotates by 90 degrees"), FMath::Abs(Current.Stamp.RotationDegrees - Before.Stamp.RotationDegrees), 90.f, 1.0f);

	// Rotate with the snap modifier: the angle snaps to Input.RotateSnapDegrees.
	Fixture.Render();
	// Re-find the rotate handle from the drawn stem (the stamp turned).
	const TArray<FRecordingPDI::FLine>& NowLines = Fixture.RenderAPI.PDI.Lines;
	const FVector2D RotateNow = NowLines.Num() == 5 ? PixelOf(NowLines[4].End - FVector(0.0, 0.0, NowLines[4].End.Z)) : RotatePixel;
	Fixture.Press(RotateNow, /*bInShift*/ true);
	const float RotationBeforeSnap = Current.Stamp.RotationDegrees;
	const FVector2D NowOffset = RotateNow - CenterPixel;
	const FVector2D Slight = CenterPixel + NowOffset.GetRotated(80.0);
	Fixture.Drag(Slight, /*bInShift*/ true);
	Fixture.Release(Slight);
	Fixture.Model->GetLayer(Before.Id, Current);
	const float Snap = Fixture.Config->Input.RotateSnapDegrees;
	TestFalse(TEXT("The snap gesture changes rotation"), FMath::IsNearlyEqual(Current.Stamp.RotationDegrees, RotationBeforeSnap, 1.e-3f));
	TestEqual(TEXT("Snapped rotation is a multiple of RotateSnapDegrees"), FMath::Fmod(FMath::Abs(Current.Stamp.RotationDegrees), Snap), 0.f, 1.e-3f);

	// Resize from a corner (aspect locked): both sides scale by the same factor, depth by the rule.
	Fixture.Render();
	const TArray<FRecordingPDI::FLine>& FrameLines = Fixture.RenderAPI.PDI.Lines;
	if (TestEqual(TEXT("Frame drawn"), FrameLines.Num(), 5))
	{
		const FVector Corner = FrameLines[1].End - FVector(0.0, 0.0, FrameLines[1].End.Z);
		const FVector2D CornerPixel = PixelOf(Corner);
		const FVector2D Outward = CornerPixel + (CornerPixel - CenterPixel) * 0.5;
		Fixture.Model->GetLayer(Before.Id, Current);
		const FVector2D SizeBefore = Current.Stamp.SizeCm;
		TestTrue(TEXT("Press on a corner handle is captured"), Fixture.Press(CornerPixel));
		Fixture.Drag(FMath::Lerp(CornerPixel, Outward, 0.5));
		Fixture.Drag(Outward);
		Fixture.Release(Outward);
		Fixture.Model->GetLayer(Before.Id, Current);
		const FVector2D Ratio = Current.Stamp.SizeCm / SizeBefore;
		TestTrue(TEXT("Corner resize grows"), Ratio.X > 1.2);
		TestEqual(TEXT("Aspect lock keeps the ratio"), Ratio.X, Ratio.Y, 1.e-3);
		TestEqual(TEXT("Depth re-derived"), Current.Stamp.DepthCm,
			FMath::Clamp(float(Current.Stamp.SizeCm.GetMax()) * Fixture.Config->Limits.DepthRatio, Fixture.Config->Limits.DepthClampCm.X, Fixture.Config->Limits.DepthClampCm.Y), 1.e-3f);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportHoverGhostTest, "CharacterCreationTools.TattooBuilder.Viewport.HoverGhost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportHoverGhostTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	// The ghost material is unlit, masked (dithered coverage) and two-sided, used with editor
	// compositing (the Patch mesh is a PDI mesh) and skeletal meshes (the Projector overlay), with the parameters the ghost sets.
	UMaterial* GhostMaterial = LoadObject<UMaterial>(nullptr, TEXT("/CharacterCreationTools/TattooBuilder/M_TattooBuilderHoverGhost.M_TattooBuilderHoverGhost"));
	if (TestNotNull(TEXT("M_TattooBuilderHoverGhost exists"), GhostMaterial))
	{
		TestTrue(TEXT("Unlit"), GhostMaterial->GetShadingModels().HasOnlyShadingModel(MSM_Unlit));
		TestEqual(TEXT("Masked (dithered coverage)"), GhostMaterial->GetBlendMode(), BLEND_Masked);
		TestTrue(TEXT("Used with editor compositing"), GhostMaterial->GetUsageByFlag(MATUSAGE_EditorCompositing));
		TestTrue(TEXT("Used with skeletal meshes"), GhostMaterial->GetUsageByFlag(MATUSAGE_SkeletalMesh));
		TestTrue(TEXT("Two-sided"), GhostMaterial->IsTwoSided());
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Ids;
		GhostMaterial->GetAllScalarParameterInfo(Infos, Ids);
		for (const TCHAR* Name : { TEXT("Opacity"), TEXT("ProjectorMode"), TEXT("MinFacing") })
		{
			TestTrue(FString::Printf(TEXT("Scalar %s"), Name), Infos.ContainsByPredicate([Name](const FMaterialParameterInfo& InInfo)
				{
					return InInfo.Name == Name;
				}));
		}
		GhostMaterial->GetAllVectorParameterInfo(Infos, Ids);
		for (const TCHAR* Name : { TEXT("ProjectorCenter"), TEXT("ProjectorRight"), TEXT("ProjectorUp"), TEXT("ProjectorNormal"), TEXT("ProjectorSize") })
		{
			TestTrue(FString::Printf(TEXT("Vector %s"), Name), Infos.ContainsByPredicate([Name](const FMaterialParameterInfo& InInfo)
				{
					return InInfo.Name == Name;
				}));
		}
		GhostMaterial->GetAllTextureParameterInfo(Infos, Ids);
		TestTrue(TEXT("Texture Artwork"), Infos.ContainsByPredicate([](const FMaterialParameterInfo& InInfo)
			{
				return InInfo.Name == TEXT("Artwork");
			}));
	}

	FViewportFixture Fixture;
	if (!RequireViewportModel(*this, Fixture))
	{
		return true;
	}

	// Not armed: no ghost.
	Fixture.Hover(CenterPixel);
	Fixture.TickUntil([]()
		{
			return false;
		}, 0.1);
	Fixture.Render();
	TestEqual(TEXT("No ghost without armed artwork"), Fixture.RenderAPI.PDI.Meshes, 0);

	// Patch mode (the default, pinned so the case holds whatever the config default): the ghost mesh appears under the cursor and never edits the state.
	Fixture.Config->Quality.HoverGhostMode = TEXT("Patch");
	Fixture.Arm();
	Fixture.Hover(CenterPixel);
	const bool bShown = Fixture.TickUntil([&Fixture]
	{
		Fixture.Render();
		return Fixture.RenderAPI.PDI.Meshes > 0;
	});
	TestTrue(*FString::Printf(TEXT("The hover ghost mesh appears under the cursor (GetStampPreviewMesh; last error '%s')"),
		*Fixture.Model->GetLastPreviewError(FCharacterTattooBuilderHoverGhost::PreviewSlot).ToString()), bShown);
	TestEqual(TEXT("Hover never edits the state"), Fixture.Model->GetLayers().Num(), 0);
	TestFalse(TEXT("Hover leaves no uncommitted change"), Fixture.Model->HasUncommittedChanges());

	// Off the skin: cleared.
	Fixture.Hover(FVector2D(5.0, 5.0));
	Fixture.TickUntil([]()
		{
			return false;
		}, 0.05);
	Fixture.Render();
	TestEqual(TEXT("The ghost clears off-skin"), Fixture.RenderAPI.PDI.Meshes, 0);

	// Projector mode: the ghost MID is the overlay material of the skin components, projector frame in its parameters; Clear restores.
	{
		const TStrongObjectPtr<USkeletalMeshComponent> Skin(NewObject<USkeletalMeshComponent>(GetTransientPackage()));
		UMaterialInterface* const PreviousOverlay = Skin->GetOverlayMaterial();
		Fixture.Config->Quality.HoverGhostMode = TEXT("Projector");
		FCharacterTattooBuilderHoverGhost Ghost(Fixture.Model.Get());
		const FRay Ray = MakeRay(CenterPixel);
		const FCharacterTattooBuilderSurfaceHit Hit = Fixture.Model->TraceSkin(Ray.Origin, Ray.Direction);
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		Fixture.Model->MakeAnchorFromHit(Hit, false, Anchor, Error);
		FCharacterTattooBuilderLayer Layer;
		Layer.Id = FGuid::NewGuid();
		Layer.Kind = ECharacterTattooBuilderLayerKind::Stamp;
		Layer.Artwork = Fixture.Art.Get();
		Layer.Stamp.Anchor = MoveTemp(Anchor);
		Layer.Stamp.SizeCm = FVector2D(6.0, 3.0);
		const TArray<TWeakObjectPtr<USkinnedMeshComponent>> Components = { TWeakObjectPtr<USkinnedMeshComponent>(Skin.Get()) };
		Ghost.Update(Layer, Components);
		UMaterialInstanceDynamic* Overlay = Cast<UMaterialInstanceDynamic>(Skin->GetOverlayMaterial());
		TestNotNull(TEXT("The model has a picker (projector frame)"), Fixture.Model->GetPicker());
		if (TestNotNull(TEXT("Projector mode sets the ghost MID as overlay"), Overlay))
		{
			TestTrue(TEXT("The ghost is visible"), Ghost.IsVisible());
			float Mode = 0.f;
			Overlay->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("ProjectorMode")), Mode);
			TestEqual(TEXT("ProjectorMode = 1"), Mode, 1.f);
			FLinearColor Center;
			Overlay->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("ProjectorCenter")), Center);
			TestTrue(TEXT("Projector centre at the hit"), FVector(Center.R, Center.G, Center.B).Equals(Hit.WorldPosition, 1.e-3));
			FLinearColor Size;
			Overlay->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("ProjectorSize")), Size);
			TestTrue(TEXT("Projector size"), FMath::IsNearlyEqual(Size.R, 6.f, 1.e-4f) && FMath::IsNearlyEqual(Size.G, 3.f, 1.e-4f));
		}
		Ghost.Clear();
		TestTrue(TEXT("Clear restores the overlay"), Skin->GetOverlayMaterial() == PreviousOverlay);
		TestFalse(TEXT("Hidden after Clear"), Ghost.IsVisible());
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderViewportDropTest, "CharacterCreationTools.TattooBuilder.Viewport.Drop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderViewportDropTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	TFunction<bool(const FVector2D&, UTexture2D*, FName, bool)> Handler;
	{
		FViewportFixture Fixture;
		if (!TestNotNull(TEXT("The ITF tool runs"), Fixture.Tool))
		{
			return false;
		}
		FCharacterTattooBuilderViewModel* ViewModel = Fixture.GetViewModel();
		TSharedPtr<FCharacterTattooBuilderViewModel> StrongViewModel;
		if (ViewModel)
		{
			StrongViewModel = ViewModel->AsShared();
		}
		TestTrue(TEXT("The tool sets the view-model's ViewportDropHandler"), StrongViewModel.IsValid() && (bool)StrongViewModel->GetViewportDropHandler());
		if (StrongViewModel.IsValid() && StrongViewModel->GetViewportDropHandler())
		{
			// Without a viewport under the position nothing is visible skin: not handled, nothing placed (synthetic op).
			TestFalse(TEXT("A drop with no viewport is not handled"), StrongViewModel->GetViewportDropHandler()(FVector2D(100.0, 100.0), Fixture.Art.Get(), PresetId, true));
			TestFalse(TEXT("Drop feedback with no viewport is not handled"), StrongViewModel->GetViewportDropHandler()(FVector2D(100.0, 100.0), Fixture.Art.Get(), PresetId, false));
			TestEqual(TEXT("Nothing placed"), Fixture.Model->GetLayers().Num(), 0);
			TestFalse(TEXT("A drop without artwork is not handled"), StrongViewModel->GetViewportDropHandler()(FVector2D(100.0, 100.0), nullptr, NAME_None, true));
		}
		Fixture.Context->ToolManager->DeactivateTool(EToolSide::Left, EToolShutdownType::Completed);
		TestTrue(TEXT("The view-model remains alive through shutdown"), StrongViewModel.IsValid());
		if (StrongViewModel.IsValid())
		{
			TestFalse(TEXT("Shutdown clears the drop handler"), (bool)StrongViewModel->GetViewportDropHandler());
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkHoverGhostTest, "CharacterCreationTools.TattooBuilder.Benchmark.HoverGhost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderBenchmarkHoverGhostTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	// Hover ghost benchmark: game-thread cost per frame of the hover sample (pick + gate + anchor + ghost update + draw) and the latency
	// from a cursor move to the ghost showing the new position, for both Quality.HoverGhostMode values. Grid surface, reference pose.
	FString Csv = TEXT("mode,frames,gt_mean_ms,gt_p95_ms,gt_max_ms,latency_mean_ms,latency_p95_ms,latency_samples,target_gt_ms\n");
	for (const TCHAR* Mode : { TEXT("Patch"), TEXT("Projector") })
	{
		FViewportFixture Fixture([Mode](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
			{
				InConfig->Quality.HoverGhostMode = Mode;
			});
		if (!RequireViewportModel(*this, Fixture))
		{
			return true;
		}
		// Projector mode needs a skin component to carry the overlay: the reference-pose test has none, so only its per-frame cost is
		// measured with a transient component (no renderer submission).
		const TStrongObjectPtr<USkeletalMeshComponent> Skin(NewObject<USkeletalMeshComponent>(GetTransientPackage()));
		FCharacterTattooBuilderHoverGhost DirectGhost(Fixture.Model.Get());
		Fixture.Arm();

		TArray<double> FrameMs;
		TArray<double> LatencyMs;
		double MoveSeconds = 0.0;
		bool bWaiting = false;
		const FDelegateHandle Ready = Fixture.Model->OnStampPreviewReadyNative.AddLambda([&](FName InSlot)
		{
			if (bWaiting && InSlot == FCharacterTattooBuilderHoverGhost::PreviewSlot)
			{
				LatencyMs.Add((FPlatformTime::Seconds() - MoveSeconds) * 1000.0);
				bWaiting = false;
			}
		});
		constexpr int32 Frames = 240;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			// A circle of radius 6 cm on the grid, a new position every 8 frames.
			const double Angle = 2.0 * UE_DOUBLE_PI * (Frame / 8) / 30.0;
			const FVector2D Pixel = PixelOf(FVector(6.0 * FMath::Cos(Angle), 6.0 * FMath::Sin(Angle), 0.0));
			if (Frame % 8 == 0)
			{
				Fixture.Hover(Pixel);
				MoveSeconds = FPlatformTime::Seconds();
				bWaiting = true;
			}
			const double Start = FPlatformTime::Seconds();
			Fixture.Model->Tick(0.016f);
			Fixture.Context->ToolManager->Tick(0.016f);
			if (FCString::Strcmp(Mode, TEXT("Projector")) == 0)
			{
				const FRay Ray = MakeRay(Pixel);
				const FCharacterTattooBuilderSurfaceHit Hit = Fixture.Model->TraceSkin(Ray.Origin, Ray.Direction);
				FCharacterTattooBuilderSurfaceAnchor Anchor;
				FText Error;
				if (Fixture.Model->MakeAnchorFromHit(Hit, true, Anchor, Error))
				{
					FCharacterTattooBuilderLayer Layer;
					Layer.Kind = ECharacterTattooBuilderLayerKind::Stamp;
					Layer.Artwork = Fixture.Art.Get();
					Layer.Stamp.Anchor = MoveTemp(Anchor);
					Layer.Stamp.SizeCm = FVector2D(6.0, 3.0);
					DirectGhost.Update(Layer, { TWeakObjectPtr<USkinnedMeshComponent>(Skin.Get()) });
					if (bWaiting && DirectGhost.IsVisible())
					{
						LatencyMs.Add((FPlatformTime::Seconds() - MoveSeconds) * 1000.0);
						bWaiting = false;
					}
				}
			}
			Fixture.Render();
			FrameMs.Add((FPlatformTime::Seconds() - Start) * 1000.0);
			FPlatformProcess::Sleep(0.001f);
		}
		Fixture.Model->OnStampPreviewReadyNative.Remove(Ready);
		DirectGhost.Clear();

		auto Stats = [](TArray<double> InValues, double& OutMean, double& OutP95, double& OutMax)
		{
			OutMean = OutP95 = OutMax = 0.0;
			if (InValues.IsEmpty())
			{
				return;
			}
			InValues.Sort();
			double Sum = 0.0;
			for (const double Value : InValues)
			{
				Sum += Value;
			}
			OutMean = Sum / InValues.Num();
			OutP95 = InValues[FMath::Min(InValues.Num() - 1, int32(InValues.Num() * 0.95))];
			OutMax = InValues.Last();
		};
		double GtMean;
		double GtP95;
		double GtMax;
		double LatMean;
		double LatP95;
		double LatMax;
		Stats(FrameMs, GtMean, GtP95, GtMax);
		Stats(LatencyMs, LatMean, LatP95, LatMax);
		Csv += FString::Printf(TEXT("%s,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%d,4\n"), Mode, FrameMs.Num(), GtMean, GtP95, GtMax, LatMean, LatP95, LatencyMs.Num());
		AddInfo(FString::Printf(TEXT("Hover ghost %s: %.3f ms mean / %.3f ms p95 game thread per frame; move->ghost %.2f ms mean over %d moves (target hover <= 4 ms)."),
			Mode, GtMean, GtP95, LatMean, LatencyMs.Num()));
		TestFalse(FString::Printf(TEXT("%s mode produced hover latency samples"), Mode), LatencyMs.IsEmpty());
	}
	WriteCsv(TEXT("hover.csv"), Csv);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderDetailsRefusedFinalValueTest, "CharacterCreationTools.TattooBuilder.Viewport.DetailsRefusedFinalValue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderDetailsRefusedFinalValueTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	// A details-panel spin drag previews; a refused final value restores the committed layer (no dangling preview), so
	// the next unrelated edit's undo entry does not carry the drag.
	FScopedTransactionBuffer Transactions;
	FViewportFixture Fixture;
	if (!TestNotNull(TEXT("The ITF tool runs"), Fixture.Tool))
	{
		return true;
	}
	UCharacterTattooBuilderLayerProperties* Properties = nullptr;
	for (UObject* Object : Fixture.Tool->GetToolProperties(/*bEnabledOnly*/ false))
	{
		Properties = Properties ? Properties : Cast<UCharacterTattooBuilderLayerProperties>(Object);
	}
	FText Error;
	FCharacterTattooBuilderUVPlacement Placement;
	Placement.Surface = FaceSurface;
	Placement.Center = FVector2D(0.4, 0.4);
	const FGuid Id = Fixture.Model->AddUVLayer(Fixture.Art.Get(), Placement, /*bInMatchTextureAspect*/ false, Error);
	FCharacterTattooBuilderLayer Original;
	if (!TestNotNull(TEXT("The layer property set"), Properties) || !TestTrue(FString::Printf(TEXT("AddUVLayer (%s)"), *Error.ToString()), Id.IsValid())
		|| !TestTrue(TEXT("GetLayer"), Fixture.Model->GetLayer(Id, Original)))
	{
		return true;
	}

	// Interactive spin steps: previews only.
	Properties->Layer = Original;
	for (int32 Step = 1; Step <= 3; ++Step)
	{
		Properties->Layer.UV.Center = FVector2D(0.4 + Step * 0.05, 0.4);
		Properties->bLastEditWasInteractive = true;
		Fixture.Tool->OnPropertyModified(Properties, nullptr);
	}
	TestTrue(TEXT("The spin steps are previewed"), Fixture.Model->HasUncommittedChanges());

	// The final value is refused (a surface the config does not have; a kind change converts the layer instead of being refused).
	Properties->Layer.UV.Surface = TEXT("NoSuchSurface");
	Properties->bLastEditWasInteractive = false;
	AddExpectedErrorPlain(TEXT("does not have"), EAutomationExpectedErrorFlags::Contains, -1);
	Fixture.Tool->OnPropertyModified(Properties, nullptr);
	FCharacterTattooBuilderLayer After;
	Fixture.Model->GetLayer(Id, After);
	TestFalse(TEXT("A refused final value leaves no uncommitted preview"), Fixture.Model->HasUncommittedChanges());
	TestTrue(TEXT("The committed layer is shown again (centre restored)"), After.UV.Center.Equals(Original.UV.Center) && Properties->Layer.UV.Center.Equals(Original.UV.Center));

	// Another edit, then undo: the original layer, not the drag's centre.
	TestTrue(TEXT("SetLayerOpacity"), Fixture.Model->SetLayerOpacity(Id, 0.5f, Error));
	if (GEditor && GEditor->Trans)
	{
		GEditor->UndoTransaction();
		FCharacterTattooBuilderLayer Undone;
		Fixture.Model->GetLayer(Id, Undone);
		TestTrue(TEXT("Undo of the next edit restores the original centre and opacity"), Undone.UV.Center.Equals(Original.UV.Center) && FMath::IsNearlyEqual(Undone.Opacity, Original.Opacity));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

namespace UE::CharacterEditInteractiveTools::Tattoo::Tests
{
	/** Every text block under a widget (the rows of the layer details are plain text blocks and property name widgets). */
	void CollectTexts(const TSharedRef<SWidget>& InWidget, TArray<FString>& OutTexts)
	{
		if (InWidget->GetType() == TEXT("STextBlock"))
		{
			OutTexts.Add(StaticCastSharedRef<STextBlock>(InWidget)->GetText().ToString());
		}
		InWidget->GetChildren()->ForEachWidget([&OutTexts](SWidget& InChild)
		{
			CollectTexts(InChild.AsShared(), OutTexts);
		});
	}

	void CollectRowTexts(const TSharedRef<IDetailTreeNode>& InNode, TArray<FString>& OutTexts)
	{
		const FNodeWidgets Widgets = InNode->CreateNodeWidgets();
		if (Widgets.NameWidget.IsValid())
		{
			CollectTexts(Widgets.NameWidget.ToSharedRef(), OutTexts);
		}
		if (Widgets.WholeRowWidget.IsValid())
		{
			CollectTexts(Widgets.WholeRowWidget.ToSharedRef(), OutTexts);
		}
		TArray<TSharedRef<IDetailTreeNode>> Children;
		InNode->GetChildren(Children);
		for (const TSharedRef<IDetailTreeNode>& Child : Children)
		{
			CollectRowTexts(Child, OutTexts);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderLayerDetailsKindRowsTest, "CharacterCreationTools.TattooBuilder.Viewport.LayerDetailsKindRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderLayerDetailsKindRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Tests;

	// The details rows follow the layer's kind: a stamp shows the stamp rows and no UV placement rows (its UV surface is always None).
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	for (const ECharacterTattooBuilderLayerKind Kind : { ECharacterTattooBuilderLayerKind::Stamp, ECharacterTattooBuilderLayerKind::UV })
	{
		const bool bStamp = Kind == ECharacterTattooBuilderLayerKind::Stamp;
		const TStrongObjectPtr<UCharacterTattooBuilderLayerProperties> Properties(NewObject<UCharacterTattooBuilderLayerProperties>(GetTransientPackage()));
		Properties->Layer.Id = FGuid::NewGuid();
		Properties->Layer.Kind = Kind;

		const TSharedRef<IPropertyRowGenerator> Generator = PropertyModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		Generator->SetObjects({ Properties.Get() });
		TArray<FString> Texts;
		for (const TSharedRef<IDetailTreeNode>& Root : Generator->GetRootTreeNodes())
		{
			CollectRowTexts(Root, Texts);
		}
		AddInfo(FString::Printf(TEXT("%s layer rows: %s"), bStamp ? TEXT("Stamp") : TEXT("UV"), *FString::Join(Texts, TEXT(" | "))));
		TestEqual(TEXT("Surface row"), Texts.Contains(TEXT("Surface")), !bStamp);
		TestEqual(TEXT("Anchored on row"), Texts.Contains(TEXT("Anchored on")), bStamp);
		TestEqual(TEXT("Stamp Placement category"), Texts.Contains(TEXT("Stamp Placement")), bStamp);
		TestEqual(TEXT("UV Placement category"), Texts.Contains(TEXT("UV Placement")), !bStamp);
	}

	// No layer selected (invalid Id): no layer rows at all.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderLayerProperties> Properties(NewObject<UCharacterTattooBuilderLayerProperties>(GetTransientPackage()));
		const TSharedRef<IPropertyRowGenerator> Generator = PropertyModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		Generator->SetObjects({ Properties.Get() });
		TArray<FString> Texts;
		for (const TSharedRef<IDetailTreeNode>& Root : Generator->GetRootTreeNodes())
		{
			CollectRowTexts(Root, Texts);
		}
		AddInfo(FString::Printf(TEXT("No layer rows: %s"), *FString::Join(Texts, TEXT(" | "))));
		TestTrue(TEXT("No layer: no rows"), Texts.IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
