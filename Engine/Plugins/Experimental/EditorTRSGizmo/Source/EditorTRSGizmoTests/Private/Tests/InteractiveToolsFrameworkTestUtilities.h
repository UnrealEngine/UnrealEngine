// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_AUTOMATION_TESTS

#include "AutomationDriverCommon.h"
#include "CQTest.h"
#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "IAutomationDriver.h"
#include "IDriverElement.h"
#include "IDriverSequence.h"
#include "LevelEditor.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Widgets/SWindow.h"
#include "UnrealWidgetFwd.h"

#define UE_API EDITORTRSGIZMOTESTS_API

namespace UE::Editor::InteractiveToolsFramework::Tests
{
	class FEditorProvider;

	inline FVector GetAxisVector(const EAxis::Type InAxis)
	{
		switch (InAxis)
		{
		case EAxis::X:
			return FVector::XAxisVector;

		case EAxis::Y:
			return FVector::YAxisVector;

		case EAxis::Z:
			return FVector::ZAxisVector;

		case EAxis::None:
		default:
			return FVector::OneVector;
		}
	}

	enum class EViewportType : uint8
	{
		Perspective,
		Orthographic,

		Max
	};

	class FTestWorld
	{
	public:
		void Initialize(const TSharedRef<FEditorProvider>& InEditorProvider);

		/** Empties the world of all actors without deleting the world itself. */
		void EmptyWorld();

		void Reset();

		/** Captures all stored actor transforms and view location for later restoration. */
		void CaptureState();

		/** Restores all stored actor transforms to previously captured state. */
		void RestoreState();

		void SetViewportCamera(const FVector& InLocation, const FRotator& InRotation);

		template <typename ActorType = AActor>
		ActorType* SpawnActor(const FName InName, const FTransform& InTransform);

		AStaticMeshActor* SpawnCube(const FName InName, const FTransform& InTransform);

		template <typename ActorType = AActor>
		ActorType* GetActor(const FName InName = NAME_Default) const;

		UWorld* GetWorld() const;

		void SelectActor(const AActor* InActor) const;

		void DeselectActor(const AActor* InActor) const;

		void ClearSelection() const;

		bool IsValid() const;

	private:
		TSharedPtr<FEditorProvider> EditorProvider = nullptr;

		TWeakObjectPtr<UWorld> World;
		TMap<FName, TWeakObjectPtr<AActor>> Actors;

		TMap<FName, FTransform> CapturedActorStates;
		FVector CapturedViewLocation = FVector::ZeroVector;
		FRotator CapturedViewRotation = FRotator::ZeroRotator;
		int32 CapturedTransactionId = INDEX_NONE;

		UTypedElementSelectionSet* ActorSelectionSet = nullptr;
	};

	/** Locator for mouse actions. */
	struct FLocator
	{
	private:
		FLocator();

	public:
		explicit FLocator(const TSharedRef<IElementLocator>& InElementLocator);

		bool bUseElementLocator = false;
		TSharedPtr<IElementLocator> ElementLocator = nullptr;

		int32 Steps = 32;
		float Time = 0.0f; // Total time (in seconds) for the action to reach this location
		TOptional<FIntPoint> Offset;	// Relative
		TOptional<FIntPoint> Location;	// Absolute

		TFunction<FVector2D(const float)> OffsetFunction = nullptr;

		/** Get the estimated time based on both the specified Time, and Steps at 30fps. */
		float GetEstimatedTime() const;

		static FLocator Empty();

		static FLocator FromWorldPositionInViewport(const TSharedRef<IElementLocator>& InViewportLocator, const FSceneView* InSceneView, const FVector& InWorldPosition);

		static FLocator FromOffsetFunction(const TFunction<FVector2D(const float)>& InOffsetFunction, const int32 InSteps);

		static FLocator FromOffset(const TSharedRef<IElementLocator>& InElementLocator, const FIntPoint& InOffset, const float& InTimeSeconds = 0.0f);
		
		static FLocator FromOffset(const FIntPoint& InOffset, const float& InTimeSeconds = 0.0f);

		void AppendToActions(IAsyncActionSequence& InActions) const;
	};

	/** Wraps an editor for testing, with viewport access etc. */
	class FEditorProvider : public TSharedFromThis<FEditorProvider>
	{
	public:
		virtual ~FEditorProvider() = default;

		virtual FEditorViewportClient* GetEditorViewportClient() const = 0;
		virtual UTypedElementSelectionSet* GetActorSelectionSet() const = 0;

		virtual bool WorldToPixel(const FVector& InWorldPosition, FVector2D& OutPixelPosition) const;

	public:
		TSharedPtr<SWindow> TopLevelWindow;

		FString ViewportWidgetPath;
		TSharedPtr<IElementLocator> ViewportLocator;
		FVector2D ViewportSize = FVector2D::One();

		UInteractiveToolsContext* ToolsContext = nullptr;
	};

	class FLevelEditorProvider : public FEditorProvider
	{
	public:
		explicit FLevelEditorProvider(const TSharedRef<ILevelEditor>& InLevelEditor);

		virtual FEditorViewportClient* GetEditorViewportClient() const override;
		virtual UTypedElementSelectionSet* GetActorSelectionSet() const override;

	private:
		TSharedPtr<ILevelEditor> LevelEditor;
	};

	template <typename Derived, typename AsserterType>
	struct TInteractionTest : public TTest<Derived, AsserterType>
	{
	protected:
		using FInteractionTest = TInteractionTest<Derived, AsserterType>;

		const FTimespan DriverWaitTimeout = FTimespan::FromSeconds(2);

		TSharedPtr<IAsyncAutomationDriver> Driver;

		TSharedPtr<IAsyncDriverElement> ViewportElement;

		/** Shared state between tests to enable re-use where appropriate. */
		struct FSharedEnvironment
		{
			TSharedPtr<FEditorProvider> EditorProvider;

			/** Store, minimize and restore these windows on test teardown. */
			TArray<TSharedRef<SWindow>> SecondaryWindows;
			FVector2D WindowSize;
			FVector2D ViewportSize;

			FSharedEnvironment()
				: EditorProvider(nullptr)
				, WindowSize()
				, ViewportSize(1920.0f, 1080.0f)
			{
			}
		};

		static TUniquePtr<FSharedEnvironment> SharedEnvironment;

		/** Test world shared across tests. */
		TUniquePtr<FTestWorld> TestWorld;

	public:
		TInteractionTest() = default;

		static void AfterAll(const FString&);

		virtual void Setup() override;

		virtual void TearDown() override;

	protected:
		/** Setup the test world - TestWorld are always valid. */
		virtual void PopulateTestWorld();

		void PopulateDefaultTestWorld();

		/** Set via the Editor VPC, rather than user interaction. */
		void SetViewportType(const EViewportType InViewportType);

#pragma region Interaction
		void DoClickDrag(FTestCommandBuilder& InCommandBuilder, const TArray<FKey>& InModifierKeys, const TArray<EMouseButtons::Type>& InMouseButtons, const FLocator& InStart, const FLocator& InEnd);
#pragma endregion Interaction
	};

	template <typename Derived, typename AsserterType>
	TUniquePtr<typename TInteractionTest<Derived, AsserterType>::FSharedEnvironment> TInteractionTest<Derived, AsserterType>::SharedEnvironment = nullptr;
}

UE_API constexpr const TCHAR* LexToString(UE::Editor::InteractiveToolsFramework::Tests::EViewportType InViewportType);

UE_API constexpr const TCHAR* LexToString(ECoordSystem InCoordinateSystem);

UE_API constexpr const TCHAR* LexToString(EAxis::Type InAxis);

UE_API constexpr const TCHAR* LexToString(EAxisList::Type InAxisList);

ENUM_RANGE_BY_COUNT(
	UE::Editor::InteractiveToolsFramework::Tests::EViewportType,
	UE::Editor::InteractiveToolsFramework::Tests::EViewportType::Max);

ENUM_RANGE_BY_FIRST_AND_LAST(
	ECoordSystem,
	ECoordSystem::COORD_World,
	ECoordSystem::COORD_Explicit);

#undef UE_API

#endif
