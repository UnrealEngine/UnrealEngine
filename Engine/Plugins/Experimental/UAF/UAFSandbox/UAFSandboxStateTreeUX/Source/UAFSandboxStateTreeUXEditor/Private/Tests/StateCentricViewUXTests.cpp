// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextStateTree.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/RigVMController.h"
#include "SStateCentricViewUX.h"
#include "SStateGraphUX.h"
#include "SStateTreeOutlinerUX.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeUXGraph.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "Tasks/AnimNextStateTreeRigVMTaskBase.h"
#include "Types/ISlateMetaData.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXLibrary.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UncookedOnlyUtils.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::UAF::StateTreeUX::Tests
{
namespace Private
{
	const TCHAR* TestAssetPath = TEXT("/Game/Scratch/StateTreeUX/STUX_Test_StateController.STUX_Test_StateController");

	/**
	 * Drives the State Centric View (UX) in its own window with synthesized Slate mouse and keyboard input,
	 * so clicks, drags and menus go through the same routing as a real user's.
	 */
	class FViewDriver
	{
	public:
		explicit FViewDriver(FAutomationTestBase& InTest)
			: Test(InTest)
		{
		}

		~FViewDriver()
		{
			if (Window.IsValid())
			{
				FSlateApplication::Get().DismissAllMenus();
				Window->RequestDestroyWindow();
			}
		}

		bool Open(UStateTree& StateTree)
		{
			View = SNew(SStateCentricViewUX, nullptr);
			OpenWidget(View.ToSharedRef(), TEXT("State Centric View (UX) - automation"));
			View->ShowStateTree(&StateTree);
			Pump(6);
			return true;
		}

		void OpenWidget(const TSharedRef<SWidget>& Content, const TCHAR* Title)
		{
			Window = SNew(SWindow)
				.Title(FText::FromString(Title))
				.ClientSize(FVector2f(1500.0f, 1300.0f))
				.ScreenPosition(FVector2f(40.0f, 40.0f))
				.AutoCenter(EAutoCenter::None)
				.SizingRule(ESizingRule::UserSized)
				// Synthesized clicks go to whatever window is on top; editor pop-ups such as the Message Log must not be
				.IsTopmostWindow(true)
				[
					Content
				];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
			Window->BringToFront(true);
		}

		void Pump(int32 Frames = 3)
		{
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				FSlateApplication::Get().Tick();
			}
		}

		/** Ticks for a stretch of real time, for animations (graph zoom and pan) that advance with elapsed time, not frames. */
		void PumpFor(double Seconds)
		{
			const double End = FPlatformTime::Seconds() + Seconds;
			while (FPlatformTime::Seconds() < End)
			{
				FPlatformProcess::Sleep(0.016f);
				Pump(1);
			}
		}

		TArray<TSharedRef<SWidget>> FindTagged(FName Tag, const TSharedPtr<SWidget>& Root = nullptr) const
		{
			TArray<TSharedRef<SWidget>> Found;
			if (Root.IsValid())
			{
				CollectTagged(Root.ToSharedRef(), Tag, Found);
			}
			else
			{
				CollectTagged(Window.ToSharedRef(), Tag, Found);
			}
			return Found;
		}

		/** The last widget tagged Tag, or null (with a test error) when there is none. */
		TSharedPtr<SWidget> FindLastTagged(FName Tag, const TSharedPtr<SWidget>& Root = nullptr) const
		{
			const TArray<TSharedRef<SWidget>> Found = FindTagged(Tag, Root);
			if (Found.IsEmpty())
			{
				Test.AddError(FString::Printf(TEXT("No widget tagged %s"), *Tag.ToString()));
				UE_LOGF(LogTemp, Warning, "UX test: no widget tagged %ls", *Tag.ToString());
				return nullptr;
			}
			return Found.Last().ToSharedPtr();
		}

		TSharedPtr<SWidget> FindFirstTagged(FName Tag, const TSharedPtr<SWidget>& Root = nullptr) const
		{
			const TArray<TSharedRef<SWidget>> Found = FindTagged(Tag, Root);
			return Found.IsEmpty() ? nullptr : Found[0].ToSharedPtr();
		}

		/** Looks through open pop-up menus, which are child windows, for a text block reading exactly Text. */
		TSharedPtr<SWidget> FindTextInMenus(const FString& Text) const
		{
			for (const TSharedRef<SWindow>& TopWindow : FSlateApplication::Get().GetInteractiveTopLevelWindows())
			{
				for (const TSharedRef<SWindow>& Child : TopWindow->GetChildWindows())
				{
					if (TSharedPtr<SWidget> Found = FindTextInWindow(Child, Text))
					{
						return Found;
					}
				}
			}
			return nullptr;
		}

		FVector2D PointIn(const TSharedRef<SWidget>& Widget, const FVector2D& Fraction = FVector2D(0.5f, 0.5f)) const
		{
			const FGeometry& Geometry = Widget->GetTickSpaceGeometry();
			return FVector2D(Geometry.GetAbsolutePositionAtCoordinates(FVector2f(Fraction)));
		}

		/** As PointIn, but a widget the step expected and did not find fails the test instead of crashing it. */
		FVector2D PointIn(const TSharedPtr<SWidget>& Widget, const FVector2D& Fraction = FVector2D(0.5f, 0.5f)) const
		{
			if (!Widget.IsValid())
			{
				Test.AddError(TEXT("A widget the step needs is missing"));
				UE_LOGF(LogTemp, Warning, "UX test: a widget the step needs is missing");
				return FVector2D::ZeroVector;
			}
			return PointIn(Widget.ToSharedRef(), Fraction);
		}

		void MoveTo(const FVector2D& Position, bool bLeftHeld = false)
		{
			TSet<FKey> Pressed;
			if (bLeftHeld)
			{
				Pressed.Add(EKeys::LeftMouseButton);
			}
			FSlateApplication::Get().ProcessMouseMoveEvent(FPointerEvent(0, 0, FVector2f(Position), FVector2f(LastPosition), Pressed, EKeys::Invalid, 0.0f, FModifierKeysState()));
			LastPosition = Position;
		}

		void Click(const FVector2D& Position, FKey Button = EKeys::LeftMouseButton)
		{
			MoveTo(Position);
			Pump(1);
			FSlateApplication::Get().ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, 0, FVector2f(Position), FVector2f(Position), { Button }, Button, 0.0f, FModifierKeysState()));
			Pump(1);
			FSlateApplication::Get().ProcessMouseButtonUpEvent(FPointerEvent(0, 0, FVector2f(Position), FVector2f(Position), {}, Button, 0.0f, FModifierKeysState()));
			Pump(3);
		}

		void Click(const TSharedPtr<SWidget>& Widget, const FVector2D& Fraction = FVector2D(0.5f, 0.5f), FKey Button = EKeys::LeftMouseButton)
		{
			if (Widget.IsValid())
			{
				Click(PointIn(Widget.ToSharedRef(), Fraction), Button);
			}
		}

		void DoubleClick(const TSharedPtr<SWidget>& Widget, const FVector2D& Fraction = FVector2D(0.5f, 0.5f))
		{
			if (!Widget.IsValid())
			{
				return;
			}
			const FVector2D Position = PointIn(Widget.ToSharedRef(), Fraction);
			Click(Position);
			FSlateApplication::Get().ProcessMouseButtonDoubleClickEvent(nullptr, FPointerEvent(0, 0, FVector2f(Position), FVector2f(Position), { EKeys::LeftMouseButton }, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
			Pump(1);
			FSlateApplication::Get().ProcessMouseButtonUpEvent(FPointerEvent(0, 0, FVector2f(Position), FVector2f(Position), {}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
			Pump(3);
		}

		void Drag(const FVector2D& From, const FVector2D& To)
		{
			MoveTo(From);
			Pump(1);
			FSlateApplication::Get().ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, 0, FVector2f(From), FVector2f(From), { EKeys::LeftMouseButton }, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
			Pump(1);
			constexpr int32 Steps = 12;
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				MoveTo(FMath::Lerp(From, To, static_cast<float>(Step) / Steps), true);
				Pump(1);
			}
			FSlateApplication::Get().ProcessMouseButtonUpEvent(FPointerEvent(0, 0, FVector2f(To), FVector2f(To), {}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
			Pump(4);
		}

		/** Drags an asset as the Content Browser and UAF Browser do: an asset drag operation entering the window, moved, then released. */
		void DragAsset(const FAssetData& Asset, const FVector2D& To)
		{
			const TSharedRef<FAssetDragDropOp> Operation = FAssetDragDropOp::New(Asset);
			const FVector2D Start = To + FVector2D(-200.0, -120.0);
			FSlateApplication::Get().ProcessDragEnterEvent(Window.ToSharedRef(), FDragDropEvent(FPointerEvent(0, 0, FVector2f(Start), FVector2f(Start), { EKeys::LeftMouseButton }, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()), Operation));
			Pump(1);
			constexpr int32 Steps = 12;
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				MoveTo(FMath::Lerp(Start, To, static_cast<float>(Step) / Steps), true);
				Pump(1);
			}
			FSlateApplication::Get().ProcessMouseButtonUpEvent(FPointerEvent(0, 0, FVector2f(To), FVector2f(To), {}, EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
			Pump(4);
		}

		void TypeText(const FString& Text)
		{
			for (const TCHAR Character : Text)
			{
				FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
				Pump(1);
			}
		}

		void PressKey(const FKey& Key, const FModifierKeysState& Modifiers = FModifierKeysState())
		{
			const uint32* CharCode = nullptr;
			const uint32* KeyCode = nullptr;
			FInputKeyManager::Get().GetCodesFromKey(Key, KeyCode, CharCode);
			const FKeyEvent Event(Key, Modifiers, 0, false, CharCode ? *CharCode : 0, KeyCode ? *KeyCode : 0);
			FSlateApplication::Get().ProcessKeyDownEvent(Event);
			FSlateApplication::Get().ProcessKeyUpEvent(Event);
			Pump(3);
		}

		/** Shift+End: selects from the caret to the end of a text field, so typing replaces it. */
		void SelectToEnd()
		{
			PressKey(EKeys::End, FModifierKeysState(true, false, false, false, false, false, false, false, false));
		}

		/** Clicks the menu entry reading Text in whatever menu is open. */
		bool PickMenuEntry(const FString& Text, bool bTypeToFilter = true)
		{
			Pump(2);
			// Long menus (hundreds of variables) only build the rows on screen, so filter first as a user would
			if (bTypeToFilter)
			{
				TypeText(Text);
				Pump(3);
			}
			const TSharedPtr<SWidget> Entry = WaitForSettledMenuEntry(Text);
			if (!Entry.IsValid())
			{
				Test.AddError(FString::Printf(TEXT("Menu entry '%s' not found; menu shows: %s; screenshots: %s"), *Text, *DescribeMenus(), *SaveWindowShots(Text)));
				FSlateApplication::Get().DismissAllMenus();
				return false;
			}
			Test.AddInfo(FString::Printf(TEXT("Picked '%s' at %s"), *Text, *PointIn(Entry.ToSharedRef()).ToString()));
			UE_LOGF(LogTemp, Display, "UX test picked: %ls", *Text);
			SaveWindowShots(FString(TEXT("pick_")) + Text);
			Click(Entry);
			return true;
		}

		/**
		 * Menus filter on a real-time delay and re-lay out as they do, so wait (in real time, not just frames) until
		 * the entry is shown and has stopped moving before clicking it.
		 */
		TSharedPtr<SWidget> WaitForSettledMenuEntry(const FString& Text, double TimeoutSeconds = 8.0)
		{
			const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
			FVector2D LastEntryPosition(-1.0, -1.0);
			int32 StableFrames = 0;
			while (FPlatformTime::Seconds() < Deadline)
			{
				const TSharedPtr<SWidget> Entry = FindTextInMenus(Text);
				// An entry that has never been laid out (still scrolled away, or not yet filtered in) has no geometry
				if (Entry.IsValid() && Entry->GetTickSpaceGeometry().GetLocalSize().X > 0.0f && !PointIn(Entry.ToSharedRef()).IsNearlyZero())
				{
					const FVector2D Position = PointIn(Entry.ToSharedRef());
					StableFrames = Position.Equals(LastEntryPosition, 0.5) ? StableFrames + 1 : 0;
					LastEntryPosition = Position;
					if (StableFrames >= 3)
					{
						return Entry;
					}
				}
				FPlatformProcess::Sleep(0.03f);
				Pump(1);
			}
			return nullptr;
		}

		/** Saves the test window and every open menu window as PNGs under Saved/Automation/UXTest. */
		FString SaveWindowShots(const FString& Label) const
		{
			TArray<TSharedRef<SWindow>> Windows;
			if (Window.IsValid())
			{
				Windows.Add(Window.ToSharedRef());
			}
			for (const TSharedRef<SWindow>& TopWindow : FSlateApplication::Get().GetInteractiveTopLevelWindows())
			{
				Windows.Append(TopWindow->GetChildWindows());
			}

			const FString Folder = FPaths::ProjectSavedDir() / TEXT("Automation/UXTest");
			const FString Safe = FPaths::MakeValidFileName(Label).Left(40);
			for (int32 Index = 0; Index < Windows.Num(); ++Index)
			{
				TArray<FColor> Pixels;
				FIntVector Size;
				if (FSlateApplication::Get().TakeScreenshot(Windows[Index], Pixels, Size) && Size.X > 0 && Size.Y > 0)
				{
					for (FColor& Pixel : Pixels)
					{
						Pixel.A = 255;
					}
					TArray64<uint8> Png;
					FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
					FFileHelper::SaveArrayToFile(Png, *FString::Printf(TEXT("%s/%s_%d.png"), *Folder, *Safe, Index));
				}
			}
			return Folder;
		}

		/**
		 * Fails the test when Widget renders blank: mostly near-white, or one flat colour with no text. Interaction checks
		 * alone passed while an overlay brush painted the whole hub card white.
		 */
		void CheckRendersContent(const TSharedPtr<SWidget>& Widget, const TCHAR* Label)
		{
			if (!Test.TestNotNull(FString::Printf(TEXT("%s: widget to capture"), Label), Widget.Get()))
			{
				return;
			}
			TArray<FColor> Pixels;
			FIntVector Size;
			if (!Test.TestTrue(FString::Printf(TEXT("%s: captured"), Label), FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty()))
			{
				return;
			}

			int32 NearWhite = 0;
			TSet<uint8> LuminanceBuckets;
			for (const FColor& Pixel : Pixels)
			{
				if (Pixel.R >= 230 && Pixel.G >= 230 && Pixel.B >= 230)
				{
					++NearWhite;
				}
				LuminanceBuckets.Add(static_cast<uint8>((Pixel.R * 3 + Pixel.G * 6 + Pixel.B) / 160));
			}
			const float NearWhiteFraction = static_cast<float>(NearWhite) / Pixels.Num();
			// Text and icons are a small share of a dark card; a quarter white means something is painted over it
			const bool bNotWashedOut = Test.TestTrue(FString::Printf(TEXT("%s: not washed out (%.0f%% near-white)"), Label, NearWhiteFraction * 100.0f), NearWhiteFraction < 0.25f);
			const bool bHasDetail = Test.TestTrue(FString::Printf(TEXT("%s: has visible detail (%d brightness levels)"), Label, LuminanceBuckets.Num()), LuminanceBuckets.Num() >= 4);
			if (!bNotWashedOut || !bHasDetail)
			{
				Test.AddInfo(FString::Printf(TEXT("%s: screenshots in %s"), Label, *SaveWindowShots(Label)));
			}
		}

		/** The first texts of every open menu, for a failure message. */
		FString DescribeMenus() const
		{
			TArray<FString> Texts;
			for (const TSharedRef<SWindow>& TopWindow : FSlateApplication::Get().GetInteractiveTopLevelWindows())
			{
				for (const TSharedRef<SWindow>& Child : TopWindow->GetChildWindows())
				{
					CollectTexts(Child, Texts);
				}
			}
			Texts.SetNum(FMath::Min(Texts.Num(), 25));
			return FString::Join(Texts, TEXT(" | "));
		}

		TSharedPtr<SWindow> Window;
		TSharedPtr<SStateCentricViewUX> View;

	private:
		static void CollectTagged(const TSharedRef<SWidget>& Widget, FName Tag, TArray<TSharedRef<SWidget>>& OutFound)
		{
			for (const TSharedRef<FTagMetaData>& MetaData : Widget->GetAllMetaData<FTagMetaData>())
			{
				if (MetaData->Tag == Tag)
				{
					OutFound.Add(Widget);
					break;
				}
			}

			FChildren* Children = Widget->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				CollectTagged(Children->GetChildAt(Index), Tag, OutFound);
			}
		}

		static void CollectTexts(const TSharedRef<SWidget>& Widget, TArray<FString>& OutTexts)
		{
			if (Widget->GetType() == "STextBlock")
			{
				OutTexts.Add(StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString());
			}
			FChildren* Children = Widget->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				CollectTexts(Children->GetChildAt(Index), OutTexts);
			}
		}

		static TSharedPtr<SWidget> FindText(const TSharedRef<SWidget>& Widget, const FString& Text)
		{
			if (Widget->GetType() == "STextBlock" && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Text)
			{
				FWidgetPath Path;
				if (FSlateApplication::Get().FindPathToWidget(Widget, Path, EVisibility::Visible))
				{
					return Widget;
				}
			}
			FChildren* Children = Widget->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				if (TSharedPtr<SWidget> Found = FindText(Children->GetChildAt(Index), Text))
				{
					return Found;
				}
			}
			return nullptr;
		}

		static TSharedPtr<SWidget> FindTextInWindow(const TSharedRef<SWindow>& InWindow, const FString& Text)
		{
			if (TSharedPtr<SWidget> Found = FindText(InWindow, Text))
			{
				return Found;
			}
			for (const TSharedRef<SWindow>& Child : InWindow->GetChildWindows())
			{
				if (TSharedPtr<SWidget> Found = FindTextInWindow(Child, Text))
				{
					return Found;
				}
			}
			return nullptr;
		}

		FAutomationTestBase& Test;
		FVector2D LastPosition = FVector2D::ZeroVector;
	};

	/**
	 * Each step is checked, then undone and redone, so every edit is proven to be exactly one undo step.
	 * Undo runs only when the step recorded its own transaction, so another user's edit is never undone.
	 */
	class FStepChecker
	{
	public:
		FStepChecker(FAutomationTestBase& InTest, FViewDriver& InDriver)
			: Test(InTest)
			, Driver(InDriver)
			, QueueLengthBeforeStep(GEditor->Trans->GetQueueLength())
		{
		}

		void Begin()
		{
			FSlateApplication::Get().DismissAllMenus();
			QueueLengthBeforeStep = GEditor->Trans->GetQueueLength();
		}

		void Check(const TCHAR* Step, TFunctionRef<bool()> IsApplied)
		{
			Test.AddInfo(FString::Printf(TEXT("Step: %s"), Step));
			UE_LOGF(LogTemp, Display, "UX test step: %ls", Step);
			const bool bApplied = IsApplied();
			Test.TestTrue(FString::Printf(TEXT("%s: applied"), Step), bApplied);
			const bool bRecordedTransaction = GEditor->Trans->GetQueueLength() > QueueLengthBeforeStep && GEditor->Trans->GetUndoCount() == 0;
			if (!Test.TestTrue(FString::Printf(TEXT("%s: recorded one undo step"), Step), bRecordedTransaction) || !bApplied)
			{
				return;
			}
			GEditor->UndoTransaction();
			Driver.Pump(3);
			Test.TestFalse(FString::Printf(TEXT("%s: one undo reverts it"), Step), IsApplied());
			GEditor->RedoTransaction();
			Driver.Pump(3);
			Test.TestTrue(FString::Printf(TEXT("%s: redo restores it"), Step), IsApplied());
		}

	private:
		FAutomationTestBase& Test;
		FViewDriver& Driver;
		int32 QueueLengthBeforeStep = 0;
	};

	/** Every state's place, name, type and logic, to put a test tree back exactly as it was. */
	class FTreeSnapshot
	{
	public:
		explicit FTreeSnapshot(const UStateTree& StateTree)
		{
			if (const UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData))
			{
				for (UStateTreeState* SubTree : EditorData->SubTrees)
				{
					if (SubTree)
					{
						Capture(*SubTree);
					}
				}
			}
		}

		void Restore(FStateTreeViewModel& ViewModel) const
		{
			for (const TPair<TWeakObjectPtr<UStateTreeState>, FSavedState>& Pair : States)
			{
				if (UStateTreeState* State = Pair.Key.Get())
				{
					State->Parent = Pair.Value.Parent.Get();
					State->Children = Pair.Value.Children;
					State->Name = Pair.Value.Name;
					State->Type = Pair.Value.Type;
					State->Transitions = Pair.Value.Transitions;
					State->Tasks = Pair.Value.Tasks;
					State->EnterConditions = Pair.Value.EnterConditions;
				}
			}
			ViewModel.NotifyAssetChangedExternally();
		}

	private:
		struct FSavedState
		{
			TWeakObjectPtr<UStateTreeState> Parent;
			TArray<TObjectPtr<UStateTreeState>> Children;
			FName Name;
			EStateTreeStateType Type = EStateTreeStateType::State;
			TArray<FStateTreeTransition> Transitions;
			TArray<FStateTreeEditorNode> Tasks;
			TArray<FStateTreeEditorNode> EnterConditions;
		};

		void Capture(UStateTreeState& State)
		{
			States.Add(&State, { State.Parent, State.Children, State.Name, State.Type, State.Transitions, State.Tasks, State.EnterConditions });
			for (UStateTreeState* Child : State.Children)
			{
				if (Child)
				{
					Capture(*Child);
				}
			}
		}

		TMap<TWeakObjectPtr<UStateTreeState>, FSavedState> States;
	};

	/**
	 * Loads the scratch test tree for one test and cleans up after it. The tests edit the real asset and undo/redo on the
	 * global transaction buffer, so on exit the buffer is reset (a later Ctrl+Z must not re-apply a mid-test state) and the
	 * hand-restored asset is marked clean. Skips when the asset is missing, already has unsaved user changes, or the editor has undo history.
	 */
	class FScopedTestAsset
	{
	public:
		explicit FScopedTestAsset(FAutomationTestBase& Test)
		{
			if (!FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(FString(TestAssetPath))))
			{
				Test.AddInfo(FString::Printf(TEXT("Skipped: test asset %s is not in this workspace"), TestAssetPath));
				return;
			}
			UAnimNextStateTree* Loaded = LoadObject<UAnimNextStateTree>(nullptr, TestAssetPath);
			if (Loaded == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("Test asset %s failed to load"), TestAssetPath));
				return;
			}
			if (Loaded->GetPackage()->IsDirty())
			{
				Test.AddWarning(TEXT("Skipped: the test asset has unsaved changes, which the test would overwrite"));
				return;
			}
			// The reset on exit clears the whole buffer, so only run where there is no user history to lose
			if (GEditor->Trans->GetQueueLength() > 0)
			{
				Test.AddWarning(TEXT("Skipped: the editor has undo history, which the test would discard. Run in a fresh editor session."));
				return;
			}
			Asset.Reset(Loaded);
		}

		~FScopedTestAsset()
		{
			if (Asset.IsValid())
			{
				GEditor->ResetTransaction(INVTEXT("UAFSandboxStateTreeUX automation test"));
				Asset->GetPackage()->SetDirtyFlag(false);
			}
		}

		UAnimNextStateTree* Get() const
		{
			return Asset.Get();
		}

	private:
		TStrongObjectPtr<UAnimNextStateTree> Asset;
	};

	/**
	 * Loading the test tree can compile the FullGASP Blueprints it references, whose compile errors are not these
	 * tests' to judge, and do not always appear.
	 */
	class FStateTreeUXTestBase : public FAutomationTestBase
	{
	public:
		FStateTreeUXTestBase(const FString& InName, bool bInComplexTask)
			: FAutomationTestBase(InName, bInComplexTask)
		{
		}

	protected:
		virtual TArray<FString> GetSuppressedLogCategories() override
		{
			TArray<FString> Categories = FAutomationTestBase::GetSuppressedLogCategories();
			Categories.Append({ TEXT("LogBlueprint"), TEXT("LogScript") });
			return Categories;
		}
	};

	UStateTreeState* FindStateByName(UStateTreeState& State, FName Name)
	{
		if (State.Name == Name)
		{
			return &State;
		}
		for (UStateTreeState* Child : State.Children)
		{
			if (UStateTreeState* Found = Child ? FindStateByName(*Child, Name) : nullptr)
			{
				return Found;
			}
		}
		return nullptr;
	}

	UStateTreeState* FindStateByName(const UStateTree& StateTree, FName Name)
	{
		const UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		for (UStateTreeState* SubTree : EditorData ? EditorData->SubTrees : TArray<TObjectPtr<UStateTreeState>>())
		{
			if (UStateTreeState* Found = SubTree ? FindStateByName(*SubTree, Name) : nullptr)
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** A sequence the animation slot accepts, to pick in the asset picker. */
	FAssetData FindPickableSequence()
	{
		TArray<FAssetData> Sequences;
		IAssetRegistry::GetChecked().GetAssetsByClass(UAnimSequence::StaticClass()->GetClassPathName(), Sequences);
		// A plain name: the asset search box reads characters such as + and - as search operators
		const FAssetData* Found = Sequences.FindByPredicate([](const FAssetData& AssetData)
		{
			const FString Name = AssetData.AssetName.ToString();
			const bool bPlainName = !Name.Contains(TEXT("+")) && !Name.Contains(TEXT("-")) && !Name.Contains(TEXT(" "));
			return bPlainName && Edits::CanUseAsAnimationAsset(AssetData);
		});
		return Found ? *Found : FAssetData();
	}

	/** A UAF chooser table, as the UAF Browser lists them. */
	FAssetData FindUsableChooser()
	{
		TArray<FAssetData> Choosers;
		IAssetRegistry::GetChecked().GetAssetsByClass(FTopLevelAssetPath(TEXT("/Script/UAFChooser.UAFAnimChooserTable")), Choosers, true);
		const FAssetData* Found = Choosers.FindByPredicate([](const FAssetData& AssetData) { return Edits::CanUseAsAnimationAsset(AssetData); });
		return Found ? *Found : FAssetData();
	}

	int32 CountModifiers(const UStateTreeState& State)
	{
		FAnimationTaskInfo Info;
		return FindAnimationTask(State, Info) ? Info.ModifierNames.Num() : INDEX_NONE;
	}

	const FStateTreeEditorNode* FindTask(const UStateTreeState& State, const FGuid& ID)
	{
		return State.Tasks.FindByPredicate([&ID](const FStateTreeEditorNode& Node) { return Node.ID == ID; });
	}

	ETaskPhase GetPhaseOf(const UStateTreeState& State, const FGuid& ID)
	{
		for (const FLogicalTask& Task : GetLogicalTasks(State))
		{
			if (Task.Node->ID == ID)
			{
				return Task.Phase;
			}
		}
		return ETaskPhase::EveryPhase;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FStateCentricViewUXInteractionTest, Private::FStateTreeUXTestBase, "UAFSandboxStateTreeUX.StateCentricView.Interactions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStateCentricViewUXInteractionTest::RunTest(const FString& Parameters)
{
	using namespace Private;

	const FScopedTestAsset TestAsset(*this);
	UAnimNextStateTree* Asset = TestAsset.Get();
	if (Asset == nullptr)
	{
		return true;
	}
	if (!TestNotNull(TEXT("State Tree"), Asset->StateTree.Get()))
	{
		return false;
	}
	UStateTree& StateTree = *Asset->StateTree;
	const TSharedRef<FStateTreeViewModel> ViewModel = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>()->FindOrAddViewModel(&StateTree);

	UStateTreeState* Loop = FindStateByName(StateTree, "Locomotion Loop");
	UStateTreeState* IdleLoop = FindStateByName(StateTree, "Idle Loop");
	UStateTreeState* Grounded = FindStateByName(StateTree, "Grounded");
	UStateTreeState* Locomotion = FindStateByName(StateTree, "Locomotion");
	if (Loop == nullptr || IdleLoop == nullptr || Grounded == nullptr || Locomotion == nullptr)
	{
		AddError(TEXT("Test states exist"));
		return false;
	}

	// The scratch tree has no UAF functions of its own; add two through the RigVM controller, as the editor does
	static const FName ConditionFunctionName("UXTest_IsReady");
	static const FName TaskFunctionName("UXTest_Run");
	IRigVMClientHost* FunctionHost = UncookedOnly::FUtils::GetEditorData(const_cast<UUAFRigVMAsset*>(Library::GetOwningAsset(StateTree)));
	URigVMController* LibraryController = FunctionHost ? FunctionHost->GetOrCreateController(FunctionHost->GetOrCreateLocalFunctionLibrary(false)) : nullptr;
	if (TestNotNull(TEXT("Function library controller"), LibraryController))
	{
		if (URigVMLibraryNode* ConditionFunction = LibraryController->AddFunctionToLibrary(ConditionFunctionName, false, FVector2D::ZeroVector, false, false))
		{
			FunctionHost->GetOrCreateController(ConditionFunction->GetContainedGraph())->AddExposedPin("Result", ERigVMPinDirection::Output, TEXT("bool"), NAME_None, TEXT("False"), false, false);
		}
		LibraryController->AddFunctionToLibrary(TaskFunctionName, true, FVector2D::ZeroVector, false, false);
	}

	FViewDriver Driver(*this);
	FStepChecker Steps(*this, Driver);
	Driver.Open(StateTree);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	ViewModel->SetViewState(Loop);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	Driver.Pump(6);
	TestNotNull(TEXT("Hub card is shown"), Driver.FindFirstTagged("UX.Card").Get());
	Driver.CheckRendersContent(Driver.FindFirstTagged("UX.Card"), TEXT("Hub card for Locomotion Loop"));

	const TArray<FStateTreeTransition> OriginalTransitions = Loop->Transitions;
	const TArray<FStateTreeEditorNode> OriginalConditions = Loop->EnterConditions;
	const TArray<FStateTreeEditorNode> OriginalTasks = Loop->Tasks;
	const FName OriginalName = Loop->Name;
	Loop->Transitions.Reset();
	ViewModel->NotifyAssetChangedExternally();
	Driver.Pump(4);

	// Background click clears the selection but keeps the centred state
	SelectState(*ViewModel, Grounded);
	Driver.Click(Driver.FindFirstTagged("UX.Background"), FVector2D(0.01f, 0.99f));
	TestFalse(TEXT("Background click clears selection"), ViewModel->HasSelection());
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	TestTrue(TEXT("Background click keeps the centred state"), ViewModel->GetViewState() == Loop);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	// A press on the card header selects the centred state; a press on the card body keeps the selection
	Driver.Click(Driver.FindFirstTagged("UX.CardHeader"), FVector2D(0.5f, 0.5f));
	TestTrue(TEXT("Card header click selects the centred state"), ViewModel->IsSelected(Loop));
	SelectState(*ViewModel, Grounded);
	Driver.Click(Driver.FindFirstTagged("UX.Box.Conditions"), FVector2D(0.3f, 0.1f));
	TestTrue(TEXT("Card body click keeps the selection"), ViewModel->IsSelected(Grounded));
	SelectState(*ViewModel, Loop);

	// Empty OUT lane: click, pick a target
	Steps.Begin();
	Driver.Click(Driver.FindFirstTagged("UX.OutLaneAdd"));
	if (Driver.PickMenuEntry(GetStatePath(*IdleLoop).ToString()))
	{
		Steps.Check(TEXT("Add transition from the empty OUT lane"), [Loop, IdleLoop]()
		{
			return Loop->Transitions.Num() == 1 && Loop->Transitions[0].State.ID == IdleLoop->ID && Loop->Transitions[0].Trigger == EStateTreeTransitionTrigger::OnTick;
		});
	}

	// Drag a pill onto the OUT lane: new transition to that state
	if (TSharedPtr<SWidget> LocomotionPill = Driver.FindFirstTagged("UX.Pill.Locomotion"))
	{
		Steps.Begin();
		Driver.Drag(Driver.PointIn(LocomotionPill), Driver.PointIn(Driver.FindFirstTagged("UX.OutLane"), FVector2D(0.5f, 0.03f)));
		Steps.Check(TEXT("Drop a pill on the OUT lane"), [Loop, Locomotion]()
		{
			return Loop->Transitions.Num() == 2 && Loop->Transitions[1].State.ID == Locomotion->ID;
		});
	}
	else
	{
		AddError(TEXT("Locomotion pill not found"));
	}

	// Drag a pill onto an OUT row: retarget
	{
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.OutRow");
		const TSharedPtr<SWidget> GroundedPill = Driver.FindFirstTagged("UX.Pill.Grounded");
		if (TestEqual(TEXT("Two OUT rows before retarget"), Rows.Num(), 2) && TestNotNull(TEXT("Grounded pill"), GroundedPill.Get()))
		{
			const FGuid FirstID = Loop->Transitions[0].ID;
			Steps.Begin();
			Driver.Drag(Driver.PointIn(GroundedPill), Driver.PointIn(Rows[0], FVector2D(0.3f, 0.5f)));
			Steps.Check(TEXT("Drop a pill on an OUT row retargets it"), [Loop, Grounded, FirstID]()
			{
				const FStateTreeTransition* Transition = Loop->Transitions.FindByPredicate([&FirstID](const FStateTreeTransition& T) { return T.ID == FirstID; });
				return Transition && Transition->State.ID == Grounded->ID && Loop->Transitions.Num() == 2;
			});
		}
	}

	// Drag the second OUT track above the first: reorder, no copies
	{
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.OutRow");
		if (TestEqual(TEXT("Two OUT rows before reorder"), Rows.Num(), 2))
		{
			const FGuid FirstID = Loop->Transitions[0].ID;
			const FGuid SecondID = Loop->Transitions[1].ID;
			const TSharedPtr<SWidget> SecondTrack = Driver.FindFirstTagged("UX.Track", Rows[1]);
			Steps.Begin();
			Driver.Drag(Driver.PointIn(SecondTrack, FVector2D(0.3f, 0.5f)), Driver.PointIn(Rows[0], FVector2D(0.3f, 0.15f)));
			Steps.Check(TEXT("Drag an OUT track to reorder"), [Loop, FirstID, SecondID]()
			{
				return Loop->Transitions.Num() == 2 && Loop->Transitions[0].ID == SecondID && Loop->Transitions[1].ID == FirstID;
			});
		}
	}

	// Right-click a track: Delete Transition
	{
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.OutRow");
		if (TestEqual(TEXT("Two OUT rows before context delete"), Rows.Num(), 2))
		{
			Steps.Begin();
			Driver.Click(Driver.FindFirstTagged("UX.Track", Rows[0]), FVector2D(0.3f, 0.5f), EKeys::RightMouseButton);
			if (Driver.PickMenuEntry(TEXT("Delete Transition  (Del)")))
			{
				Steps.Check(TEXT("Right-click Delete Transition"), [Loop]() { return Loop->Transitions.Num() == 1; });
			}
		}
	}

	// Hover x on the remaining row
	{
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.OutRow");
		if (TestEqual(TEXT("One OUT row before x"), Rows.Num(), 1))
		{
			Driver.MoveTo(Driver.PointIn(Rows[0]));
			Driver.Pump(3);
			Steps.Begin();
			Driver.Click(Driver.FindFirstTagged("UX.Remove", Rows[0]));
			Steps.Check(TEXT("Hover x removes a transition"), [Loop]() { return Loop->Transitions.IsEmpty(); });
		}
	}

	// Conditions: add, flip, remove
	const TArray<const UScriptStruct*> ConditionStructs = Edits::GetPickableNodeStructs(*ViewModel, Edits::ENodePickerKind::EnterCondition);
	const UScriptStruct* const* InvertibleCondition = ConditionStructs.FindByPredicate([](const UScriptStruct* Struct)
	{
		return FindInvertProperty(Struct) != nullptr;
	});
	if (TestNotNull(TEXT("An invertible condition type exists"), InvertibleCondition))
	{
		const int32 ConditionsBefore = Loop->EnterConditions.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.Conditions")));
		if (Driver.PickMenuEntry((*InvertibleCondition)->GetDisplayNameText().ToString()))
		{
			Steps.Check(TEXT("Add an enter condition"), [Loop, ConditionsBefore]() { return Loop->EnterConditions.Num() == ConditionsBefore + 1; });

			const TArray<TSharedRef<SWidget>> Ticks = Driver.FindTagged("UX.Tick");
			if (TestTrue(TEXT("Tick shown for the new condition"), Ticks.Num() > 0))
			{
				Steps.Begin();
				Driver.Click(Ticks.Last().ToSharedPtr());
				Steps.Check(TEXT("Tick flips the condition"), [Loop]() { return IsConditionInverted(Loop->EnterConditions.Last()); });
			}

			const TArray<TSharedRef<SWidget>> ConditionRows = Driver.FindTagged("UX.Row", Driver.FindFirstTagged("UX.Box.Conditions"));
			if (TestTrue(TEXT("Condition row shown"), ConditionRows.Num() > 0))
			{
				Driver.MoveTo(Driver.PointIn(ConditionRows.Last()));
				Driver.Pump(3);
				Steps.Begin();
				Driver.Click(Driver.FindFirstTagged("UX.Remove", ConditionRows.Last().ToSharedPtr()));
				Steps.Check(TEXT("Hover x removes the condition"), [Loop, ConditionsBefore]() { return Loop->EnterConditions.Num() == ConditionsBefore; });
			}
		}
	}

	// Tasks: add in On Enter, drag to On Exit, right-click to On Update, remove
	const TArray<const UScriptStruct*> TaskStructs = Edits::GetPickableNodeStructs(*ViewModel, Edits::ENodePickerKind::Task);
	const UScriptStruct* const* PhasedTask = TaskStructs.FindByPredicate([](const UScriptStruct* Struct)
	{
		// The raw function task is not offered (it would have no function); the Functions section covers those
		return FindCallFrequencyProperty(Struct) != nullptr && !Struct->IsChildOf(FAnimNextStateTreeRigVMTaskBase::StaticStruct());
	});
	if (TestNotNull(TEXT("A task type with a phase choice exists"), PhasedTask))
	{
		const int32 TasksBefore = Loop->Tasks.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.On Enter")));
		if (Driver.PickMenuEntry((*PhasedTask)->GetDisplayNameText().ToString()))
		{
			Steps.Check(TEXT("Add a task to On Enter"), [Loop, TasksBefore]()
			{
				return Loop->Tasks.Num() == TasksBefore + 1 && GetPhaseOf(*Loop, Loop->Tasks.Last().ID) == ETaskPhase::OnEnter;
			});

			const FGuid TaskID = Loop->Tasks.Last().ID;
			const TArray<TSharedRef<SWidget>> TaskRows = Driver.FindTagged("UX.TaskRow", Driver.FindFirstTagged("UX.Box.On Enter"));
			if (TestTrue(TEXT("Task row shown in On Enter"), TaskRows.Num() > 0))
			{
				Steps.Begin();
				Driver.Drag(Driver.PointIn(TaskRows.Last(), FVector2D(0.4f, 0.5f)), Driver.PointIn(Driver.FindFirstTagged("UX.Box.On Exit")));
				Steps.Check(TEXT("Drag a task to On Exit"), [Loop, TaskID]() { return GetPhaseOf(*Loop, TaskID) == ETaskPhase::OnExit; });
			}

			const TArray<TSharedRef<SWidget>> ExitRows = Driver.FindTagged("UX.TaskRow", Driver.FindFirstTagged("UX.Box.On Exit"));
			if (TestTrue(TEXT("Task row shown in On Exit"), ExitRows.Num() > 0))
			{
				Steps.Begin();
				Driver.Click(ExitRows.Last().ToSharedPtr(), FVector2D(0.4f, 0.5f), EKeys::RightMouseButton);
				if (Driver.PickMenuEntry(TEXT("On Update")))
				{
					Steps.Check(TEXT("Right-click Run In On Update"), [Loop, TaskID]() { return GetPhaseOf(*Loop, TaskID) == ETaskPhase::OnUpdate; });
				}
			}

			const TArray<TSharedRef<SWidget>> UpdateRows = Driver.FindTagged("UX.Row", Driver.FindFirstTagged("UX.Box.On Update"));
			if (TestTrue(TEXT("Task row shown in On Update"), UpdateRows.Num() > 0))
			{
				Driver.MoveTo(Driver.PointIn(UpdateRows.Last()));
				Driver.Pump(3);
				Steps.Begin();
				Driver.Click(Driver.FindFirstTagged("UX.Remove", UpdateRows.Last().ToSharedPtr()));
				Steps.Check(TEXT("Hover x removes the task"), [Loop, TaskID]() { return FindTask(*Loop, TaskID) == nullptr; });
			}
		}
	}

	// Modifiers: add, remove
	const TArray<const UScriptStruct*> ModifierStructs = Edits::GetPickableNodeStructs(*ViewModel, Edits::ENodePickerKind::Modifier);
	if (TestTrue(TEXT("Modifier types exist"), !ModifierStructs.IsEmpty()))
	{
		const int32 ModifiersBefore = CountModifiers(*Loop);
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.Modifiers")));
		if (Driver.PickMenuEntry(ModifierStructs[0]->GetDisplayNameText().ToString()))
		{
			Steps.Check(TEXT("Add a modifier"), [Loop, ModifiersBefore]() { return CountModifiers(*Loop) == ModifiersBefore + 1; });

			const TArray<TSharedRef<SWidget>> ModifierRows = Driver.FindTagged("UX.Row", Driver.FindFirstTagged("UX.Box.Modifiers"));
			if (TestTrue(TEXT("Modifier rows shown"), ModifierRows.Num() > 0))
			{
				Driver.MoveTo(Driver.PointIn(ModifierRows.Last()));
				Driver.Pump(3);
				Steps.Begin();
				Driver.Click(Driver.FindFirstTagged("UX.Remove", ModifierRows.Last().ToSharedPtr()));
				Steps.Check(TEXT("Hover x removes a modifier"), [Loop, ModifiersBefore]() { return CountModifiers(*Loop) == ModifiersBefore; });
			}
		}

		// The Modifiers box folds to one counted line, and unfolds again
		if (CountModifiers(*Loop) > 0)
		{
			// Collapsed widgets keep their last geometry, so "shown" means visible all the way up the parent chain
			auto IsShownWidget = [](TSharedPtr<SWidget> Widget)
			{
				for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
				{
					if (!Widget->GetVisibility().IsVisible())
					{
						return false;
					}
				}
				return true;
			};
			auto IsShown = [&Driver, &IsShownWidget](FName Tag)
			{
				const TSharedPtr<SWidget> Widget = Driver.FindFirstTagged(Tag);
				return Widget.IsValid() && IsShownWidget(Widget);
			};
			Driver.Click(Driver.FindFirstTagged("UX.Fold.Modifiers"));
			Driver.Pump(3);
			TestTrue(TEXT("Folding Modifiers shows the counted line"), IsShown("UX.Folded.Modifiers"));
			const TArray<TSharedRef<SWidget>> FoldedRows = Driver.FindTagged("UX.Row", Driver.FindFirstTagged("UX.Box.Modifiers"));
			TestFalse(TEXT("Folding Modifiers hides its rows"), FoldedRows.ContainsByPredicate([&IsShownWidget](const TSharedRef<SWidget>& Row) { return IsShownWidget(Row.ToSharedPtr()); }));
			Driver.Click(Driver.FindFirstTagged("UX.Fold.Modifiers"));
			Driver.Pump(3);
			TestFalse(TEXT("Unfolding Modifiers hides the counted line"), IsShown("UX.Folded.Modifiers"));
		}
	}

	// Enter condition picked by variable name, then its inline operator and value
	const TArray<Library::FVariableEntry> Variables = Library::GetVariables(StateTree);
	const Library::FVariableEntry* FloatVariable = Variables.FindByPredicate([](const Library::FVariableEntry& Entry)
	{
		return Entry.Type.GetContainerType() == EPropertyBagContainerType::None
			&& (Entry.Type.GetValueType() == EPropertyBagPropertyType::Float || Entry.Type.GetValueType() == EPropertyBagPropertyType::Double);
	});
	const Library::FVariableEntry* BoolVariable = Variables.FindByPredicate([](const Library::FVariableEntry& Entry)
	{
		return Entry.Type.GetContainerType() == EPropertyBagContainerType::None && Entry.Type.GetValueType() == EPropertyBagPropertyType::Bool;
	});
	TestNotNull(TEXT("The tree can see a bool variable"), BoolVariable);
	if (TestNotNull(TEXT("The tree can see a float variable"), FloatVariable))
	{
		const int32 ConditionsBefore = Loop->EnterConditions.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.Conditions")));
		if (Driver.PickMenuEntry(FloatVariable->Name.ToString()))
		{
			Steps.Check(TEXT("Pick a variable as an enter condition"), [Loop, ConditionsBefore, FloatVariable]()
			{
				const TOptional<Edits::FCompareInfo> Compare = Loop->EnterConditions.Num() == ConditionsBefore + 1 ? Edits::GetCompareInfo(Loop->EnterConditions.Last()) : TOptional<Edits::FCompareInfo>();
				return Compare.IsSet() && Compare->Kind == Edits::ECompareKind::Float && Compare->VariableName == FloatVariable->Name;
			});

			if (Loop->EnterConditions.Num() != ConditionsBefore + 1)
			{
				AddError(TEXT("The variable condition was not added; skipping its inline editors"));
			}
			else
			{
				Steps.Begin();
				Driver.Click(Driver.FindLastTagged("UX.Operator"));
				if (Driver.PickMenuEntry(TEXT(">")))
				{
					Steps.Check(TEXT("Inline operator"), [Loop]()
					{
						const TOptional<Edits::FCompareInfo> Compare = Edits::GetCompareInfo(Loop->EnterConditions.Last());
						return Compare.IsSet() && Compare->Operator == UE::StateTree::EComparisonOperator::Greater;
					});
				}
	
				Steps.Begin();
				Driver.Click(Driver.FindLastTagged("UX.ValueField"));
				Driver.PressKey(EKeys::Home);
				Driver.SelectToEnd();
				Driver.TypeText(TEXT("0.5"));
				Driver.PressKey(EKeys::Enter);
				Steps.Check(TEXT("Inline compare value"), [Loop]()
				{
					const TOptional<Edits::FCompareInfo> Compare = Edits::GetCompareInfo(Loop->EnterConditions.Last());
					return Compare.IsSet() && FMath::IsNearlyEqual(Compare->Number, 0.5);
				});
			}
		}
	}

	// Reorder enter conditions by dragging
	if (BoolVariable && FloatVariable)
	{
		Edits::AddVariableCondition(*Loop, FGuid(), *BoolVariable);
		Driver.Pump(4);
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.NodeRow", Driver.FindFirstTagged("UX.Box.Conditions"));
		if (TestTrue(TEXT("Two condition rows to reorder"), Rows.Num() >= 2))
		{
			const FGuid LastID = Loop->EnterConditions.Last().ID;
			const FGuid PreviousID = Loop->EnterConditions[Loop->EnterConditions.Num() - 2].ID;
			Steps.Begin();
			Driver.Drag(Driver.PointIn(Rows.Last(), FVector2D(0.5f, 0.5f)), Driver.PointIn(Rows[Rows.Num() - 2], FVector2D(0.5f, 0.15f)));
			Steps.Check(TEXT("Drag a condition to reorder"), [Loop, LastID, PreviousID]()
			{
				const int32 Num = Loop->EnterConditions.Num();
				return Num >= 2 && Loop->EnterConditions[Num - 2].ID == LastID && Loop->EnterConditions[Num - 1].ID == PreviousID;
			});
		}
	}

	// Set Variable task picked by name, with its inline value
	if (BoolVariable)
	{
		const int32 TasksBefore = Loop->Tasks.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.On Enter")));
		if (Driver.PickMenuEntry(FString::Printf(TEXT("Set %s"), *BoolVariable->Name.ToString())))
		{
			Steps.Check(TEXT("Pick Set <variable> as a task"), [Loop, TasksBefore, BoolVariable]()
			{
				const TOptional<Edits::FSetValueInfo> SetValue = Loop->Tasks.Num() == TasksBefore + 1 ? Edits::GetSetValueInfo(Loop->Tasks.Last()) : TOptional<Edits::FSetValueInfo>();
				return SetValue.IsSet() && SetValue->VariableName == BoolVariable->Name && GetPhaseOf(*Loop, Loop->Tasks.Last().ID) == ETaskPhase::OnEnter;
			});

			const TOptional<Edits::FSetValueInfo> SetValueBefore = Loop->Tasks.IsEmpty() ? TOptional<Edits::FSetValueInfo>() : Edits::GetSetValueInfo(Loop->Tasks.Last());
			const bool bBefore = SetValueBefore.IsSet() && SetValueBefore->Number != 0.0;
			Steps.Begin();
			Driver.Click(Driver.FindLastTagged("UX.ValueCheck"));
			Steps.Check(TEXT("Inline Set value"), [Loop, bBefore]()
			{
				const TOptional<Edits::FSetValueInfo> SetValue = Edits::GetSetValueInfo(Loop->Tasks.Last());
				return SetValue.IsSet() && (SetValue->Number != 0.0) != bBefore;
			});
		}
	}

	// Function task picked by name
	const TArray<Library::FFunctionEntry> Functions = Library::GetFunctions(StateTree);
	if (Functions.IsEmpty())
	{
		// Say where functions were looked for, so an empty list can be told apart from a broken lookup
		const UUAFRigVMAsset* TreeAsset = Library::GetOwningAsset(StateTree);
		TArray<FString> Sources;
		if (TreeAsset)
		{
			Sources.Add(TreeAsset->GetName());
			for (const TObjectPtr<const UUAFRigVMAsset>& Referenced : TreeAsset->GetReferencedVariableAssets())
			{
				Sources.Add(Referenced ? Referenced->GetName() : TEXT("null"));
			}
		}
		AddInfo(FString::Printf(TEXT("No functions found in: %s"), *FString::Join(Sources, TEXT(", "))));
	}
	TestTrue(TEXT("The bool test function is listed as a condition"), Functions.ContainsByPredicate([](const Library::FFunctionEntry& Entry) { return Entry.Header.Name == ConditionFunctionName && Entry.bReturnsBool; }));
	if (TestTrue(TEXT("The tree can see UAF functions"), !Functions.IsEmpty()))
	{
		const int32 ConditionsBefore = Loop->EnterConditions.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.Conditions")));
		if (Driver.PickMenuEntry(ConditionFunctionName.ToString()))
		{
			Steps.Check(TEXT("Pick a function as an enter condition"), [Loop, ConditionsBefore]()
			{
				return Loop->EnterConditions.Num() == ConditionsBefore + 1 && GetConditionKind(Loop->EnterConditions.Last()) == EConditionKind::Function;
			});
		}

		const int32 TasksBefore = Loop->Tasks.Num();
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.Box.On Exit")));
		if (Driver.PickMenuEntry(TaskFunctionName.ToString()))
		{
			Steps.Check(TEXT("Pick a function as a task"), [Loop, TasksBefore]()
			{
				return Loop->Tasks.Num() == TasksBefore + 1 && GetPhaseOf(*Loop, Loop->Tasks.Last().ID) == ETaskPhase::OnExit;
			});
		}
	}

	// Reorder modifiers by dragging
	{
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.NodeRow", Driver.FindFirstTagged("UX.Box.Modifiers"));
		FAnimationTaskInfo Before;
		if (FindAnimationTask(*Loop, Before) && TestTrue(TEXT("Two modifier rows to reorder"), Rows.Num() >= 2))
		{
			const FString First = Before.ModifierNames[0].ToString();
			const FString Second = Before.ModifierNames[1].ToString();
			Steps.Begin();
			Driver.Drag(Driver.PointIn(Rows[1], FVector2D(0.5f, 0.5f)), Driver.PointIn(Rows[0], FVector2D(0.5f, 0.15f)));
			Steps.Check(TEXT("Drag a modifier to reorder"), [Loop, First, Second]()
			{
				FAnimationTaskInfo After;
				return FindAnimationTask(*Loop, After) && After.ModifierNames.Num() >= 2 && After.ModifierNames[0].ToString() == Second && After.ModifierNames[1].ToString() == First;
			});
		}
	}

	// Transition conditions: add by variable in the expanded body, flip, remove
	if (BoolVariable)
	{
		Edits::AddTransition(*ViewModel, *Loop, IdleLoop);
		const FGuid TransitionID = Loop->Transitions.Last().ID;
		Driver.Pump(4);
		const TArray<TSharedRef<SWidget>> Rows = Driver.FindTagged("UX.OutRow");
		if (TestTrue(TEXT("OUT row for the transition"), Rows.Num() > 0))
		{
			Driver.DoubleClick(Driver.FindFirstTagged("UX.Track", Rows.Last()), FVector2D(0.5f, 0.5f));
			Steps.Begin();
			Driver.Click(Driver.FindFirstTagged("UX.AddTransitionCondition"));
			if (Driver.PickMenuEntry(BoolVariable->Name.ToString()))
			{
				auto FindTransition = [Loop, TransitionID]() { return Loop->Transitions.FindByPredicate([&TransitionID](const FStateTreeTransition& T) { return T.ID == TransitionID; }); };
				Steps.Check(TEXT("Add a transition condition by variable"), [FindTransition]()
				{
					const FStateTreeTransition* Transition = FindTransition();
					return Transition && Transition->Conditions.Num() == 1;
				});

				const TArray<TSharedRef<SWidget>> OutRows = Driver.FindTagged("UX.OutRow");
				Steps.Begin();
				Driver.Click(Driver.FindFirstTagged("UX.Tick", OutRows.Last().ToSharedPtr()));
				Steps.Check(TEXT("Flip a transition condition"), [FindTransition]()
				{
					const FStateTreeTransition* Transition = FindTransition();
					return Transition && Transition->Conditions.Num() == 1 && IsConditionInverted(Transition->Conditions[0]);
				});

				const TSharedPtr<SWidget> ConditionRow = Driver.FindFirstTagged("UX.Row", Driver.FindLastTagged("UX.OutRow"));
				Driver.MoveTo(Driver.PointIn(ConditionRow));
				Driver.Pump(3);
				Steps.Begin();
				Driver.Click(Driver.FindFirstTagged("UX.Remove", ConditionRow));
				Steps.Check(TEXT("Remove a transition condition"), [FindTransition]()
				{
					const FStateTreeTransition* Transition = FindTransition();
					return Transition && Transition->Conditions.IsEmpty();
				});
			}
		}
	}

	// Animation asset: clear with x, then pick a sequence with the pencil
	{
		FAnimationTaskInfo Before;
		FindAnimationTask(*Loop, Before);
		Steps.Begin();
		Driver.Click(Driver.FindFirstTagged("UX.Remove", Driver.FindFirstTagged("UX.ClearAnimation")));
		Steps.Check(TEXT("Clear the animation asset"), [Loop]()
		{
			FAnimationTaskInfo After;
			return FindAnimationTask(*Loop, After) && After.Asset == nullptr;
		});

		const FAssetData Sequence = FindPickableSequence();
		if (TestTrue(TEXT("A playable sequence exists to pick"), Sequence.IsValid()))
		{
			Steps.Begin();
			Driver.Click(Driver.FindFirstTagged("UX.Add", Driver.FindFirstTagged("UX.PickAnimation")));
			Driver.Pump(10);
			Driver.TypeText(Sequence.AssetName.ToString());
			Driver.Pump(30);
			if (Driver.PickMenuEntry(Sequence.AssetName.ToString(), false))
			{
				Steps.Check(TEXT("Pick an animation asset"), [Loop, Sequence]()
				{
					FAnimationTaskInfo After;
					return FindAnimationTask(*Loop, After) && After.Asset && After.Asset->GetFName() == Sequence.AssetName;
				});
			}
			FSlateApplication::Get().DismissAllMenus();
		}

		// Drop a chooser from the UAF Browser anywhere on the card (here its header)
		const FAssetData Chooser = FindUsableChooser();
		if (TestTrue(TEXT("A UAF chooser exists to drop"), Chooser.IsValid()))
		{
			AddInfo(FString::Printf(TEXT("Dropping chooser %s"), *Chooser.AssetName.ToString()));
			Steps.Begin();
			Driver.DragAsset(Chooser, Driver.PointIn(Driver.FindFirstTagged("UX.CardHeader")));
			Steps.Check(TEXT("Drop a chooser on the card"), [Loop, Chooser]()
			{
				FAnimationTaskInfo After;
				return FindAnimationTask(*Loop, After) && After.Asset && After.Asset->GetFName() == Chooser.AssetName;
			});
		}
	}

	// Rename from the card header
	{
		Steps.Begin();
		Driver.DoubleClick(Driver.FindFirstTagged("UX.CardHeader"), FVector2D(0.5f, 0.5f));
		Driver.PressKey(EKeys::End);
		Driver.TypeText(TEXT(" UX"));
		Driver.PressKey(EKeys::Enter);
		const FName NewName(*(OriginalName.ToString() + TEXT(" UX")));
		Steps.Check(TEXT("Rename from the card header"), [Loop, NewName]() { return Loop->Name == NewName; });
	}

	// Keyboard: F2 renames the centred card, T adds an OUT transition, Enter centres the selection
	{
		Driver.Click(Driver.FindFirstTagged("UX.Background"), FVector2D(0.01f, 0.99f));
		const FName NameBefore = Loop->Name;
		Steps.Begin();
		Driver.PressKey(EKeys::F2);
		Driver.PressKey(EKeys::End);
		Driver.TypeText(TEXT(" K"));
		Driver.PressKey(EKeys::Enter);
		const FName NewName(*(NameBefore.ToString() + TEXT(" K")));
		Steps.Check(TEXT("F2 renames the centred card"), [Loop, NewName]() { return Loop->Name == NewName; });

		Driver.Click(Driver.FindFirstTagged("UX.Background"), FVector2D(0.01f, 0.99f));
		const int32 TransitionsBefore = Loop->Transitions.Num();
		Steps.Begin();
		Driver.PressKey(EKeys::T);
		if (Driver.PickMenuEntry(GetStatePath(*Grounded).ToString()))
		{
			Steps.Check(TEXT("T adds an OUT transition"), [Loop, Grounded, TransitionsBefore]()
			{
				return Loop->Transitions.Num() == TransitionsBefore + 1 && Loop->Transitions.Last().State.ID == Grounded->ID;
			});
		}

		// A track press selects the transition itself; Delete removes it; Esc clears the selection
		const TArray<TSharedRef<SWidget>> OutRows = Driver.FindTagged("UX.OutRow");
		if (TestTrue(TEXT("OUT rows to select a transition from"), !OutRows.IsEmpty()) && !Loop->Transitions.IsEmpty())
		{
			const FGuid SelectedID = Loop->Transitions.Last().ID;
			Driver.Click(Driver.FindFirstTagged("UX.Track", OutRows.Last()), FVector2D(0.5f, 0.5f));
			TestTrue(TEXT("Track click selects the transition"), TransitionSelection::IsSelected(StateTree, SelectedID));
			Steps.Begin();
			Driver.PressKey(EKeys::Delete);
			Steps.Check(TEXT("Delete removes the selected transition"), [Loop, SelectedID]()
			{
				return !Loop->Transitions.ContainsByPredicate([&SelectedID](const FStateTreeTransition& T) { return T.ID == SelectedID; });
			});
			SelectState(*ViewModel, Grounded);
			Driver.Pump(2);
			Driver.PressKey(EKeys::Escape);
			TestFalse(TEXT("Esc clears the selection"), ViewModel->HasSelection() || TransitionSelection::HasSelection(StateTree));
		}

		Driver.Click(Driver.FindFirstTagged("UX.Background"), FVector2D(0.01f, 0.99f));
		SelectState(*ViewModel, Grounded);
		Driver.Pump(2);
		Driver.PressKey(EKeys::Enter);
		Driver.Pump(4);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		TestTrue(TEXT("Enter centres the selected state"), ViewModel->GetViewState() == Grounded);
		ViewModel->SetViewState(Loop);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		Driver.Pump(4);
	}

	// Compile reports in the toolbar
	{
		Driver.Click(Driver.FindFirstTagged("UX.Compile"));
		Driver.Pump(3);
		const TSharedPtr<SWidget> Summary = Driver.FindFirstTagged("UX.CompileSummary");
		const FString SummaryText = Summary.IsValid() ? StaticCastSharedPtr<STextBlock>(Summary)->GetText().ToString() : FString();
		AddInfo(FString::Printf(TEXT("Compile summary: %s"), *SummaryText));
		TestFalse(TEXT("Compile shows a result"), SummaryText.IsEmpty());
	}

	// Leave the scratch asset as it was
	Loop->Transitions = OriginalTransitions;
	Loop->EnterConditions = OriginalConditions;
	Loop->Tasks = OriginalTasks;
	Loop->Name = OriginalName;
	ViewModel->NotifyAssetChangedExternally();
	Driver.Pump(2);

	// Only once nothing calls them any more, so removing them leaves no dangling function references
	if (LibraryController)
	{
		LibraryController->RemoveFunctionFromLibrary(ConditionFunctionName, false, false);
		LibraryController->RemoveFunctionFromLibrary(TaskFunctionName, false, false);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FStateGraphUXInteractionTest, Private::FStateTreeUXTestBase, "UAFSandboxStateTreeUX.StateGraph.Interactions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStateGraphUXInteractionTest::RunTest(const FString& Parameters)
{
	using namespace Private;

	const FScopedTestAsset TestAsset(*this);
	UAnimNextStateTree* Asset = TestAsset.Get();
	if (Asset == nullptr)
	{
		return true;
	}
	if (!TestNotNull(TEXT("State Tree"), Asset->StateTree.Get()))
	{
		return false;
	}
	UStateTree& StateTree = *Asset->StateTree;
	const TSharedRef<FStateTreeViewModel> ViewModel = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>()->FindOrAddViewModel(&StateTree);
	UStateTreeState* Loop = FindStateByName(StateTree, "Locomotion Loop");
	UStateTreeState* IdleLoop = FindStateByName(StateTree, "Idle Loop");
	UStateTreeState* Locomotion = FindStateByName(StateTree, "Locomotion");
	if (Loop == nullptr || IdleLoop == nullptr || Locomotion == nullptr)
	{
		AddError(TEXT("Test states exist"));
		return false;
	}
	const FTreeSnapshot Snapshot(StateTree);

	FViewDriver Driver(*this);
	FStepChecker Steps(*this, Driver);
	const TSharedRef<SStateGraphUX> GraphView = SNew(SStateGraphUX, nullptr);
	Driver.OpenWidget(GraphView, TEXT("State Graph (UX) - automation"));
	GraphView->ShowStateTree(&StateTree);
	Driver.PumpFor(1.5);
	Driver.SaveWindowShots(TEXT("graph_open"));

	auto FindCard = [&Driver](const UStateTreeState* State)
	{
		return Driver.FindFirstTagged(*FString::Printf(TEXT("UX.GraphCard.%s"), *State->Name.ToString()));
	};
	const TSharedPtr<SWidget> IdleCard = FindCard(IdleLoop);
	const TSharedPtr<SWidget> LoopCard = FindCard(Loop);
	const TSharedPtr<SWidget> LocomotionCard = FindCard(Locomotion);
	if (!TestTrue(TEXT("Cards are shown for the test states"), IdleCard.IsValid() && LoopCard.IsValid() && LocomotionCard.IsValid()))
	{
		return false;
	}
	const TSharedPtr<SWidget> Summary = Driver.FindFirstTagged("UX.GraphSummary");
	TestTrue(TEXT("Footer counts states"), Summary.IsValid() && StaticCastSharedPtr<STextBlock>(Summary)->GetText().ToString().Contains(TEXT("states")));

	// Clicking a card's header or its body selects its state
	Driver.Click(Driver.FindFirstTagged("UX.GraphHeader", IdleCard));
	if (!TestTrue(TEXT("Header click selects the state"), ViewModel->IsSelected(IdleLoop)))
	{
		const UStateTreeState* Selected = ViewModel->GetLastSelectedState();
		AddInfo(FString::Printf(TEXT("Header at %s; selected %s"), *Driver.PointIn(Driver.FindFirstTagged("UX.GraphHeader", FindCard(IdleLoop))).ToString(), Selected ? *Selected->Name.ToString() : TEXT("nothing")));
		Driver.SaveWindowShots(TEXT("graph_header_click"));
	}
	Driver.Click(LoopCard, FVector2D(0.5f, 0.8f));
	TestTrue(TEXT("Card body click selects the state"), ViewModel->IsSelected(Loop) && !ViewModel->IsSelected(IdleLoop));

	// Dragging a header onto another card adds a transition
	{
		const int32 TransitionsBefore = IdleLoop->Transitions.Num();
		Steps.Begin();
		Driver.Drag(Driver.PointIn(Driver.FindFirstTagged("UX.GraphHeader", FindCard(IdleLoop))), Driver.PointIn(FindCard(Loop), FVector2D(0.5f, 0.7f)));
		Steps.Check(TEXT("Drag a header onto a card adds a transition"), [IdleLoop, Loop, TransitionsBefore]()
		{
			return IdleLoop->Transitions.Num() == TransitionsBefore + 1 && IdleLoop->Transitions.Last().State.ID == Loop->ID;
		});
		Driver.SaveWindowShots(TEXT("graph_connected"));
	}

	// Double-click frames a card; F fits the whole graph again
	{
		const TSharedPtr<SGraphEditor> GraphEditor = GraphView->GetGraphEditor();
		FVector2f FitLocation;
		float FitZoom = 1.0f;
		GraphEditor->GetViewLocation(FitLocation, FitZoom);
		Driver.DoubleClick(FindCard(IdleLoop), FVector2D(0.5f, 0.8f));
		Driver.PumpFor(1.5);
		FVector2f FramedLocation;
		float FramedZoom = 1.0f;
		GraphEditor->GetViewLocation(FramedLocation, FramedZoom);
		AddInfo(FString::Printf(TEXT("Zoom fit %.3f, framed %.3f"), FitZoom, FramedZoom));
		Driver.SaveWindowShots(TEXT("graph_framed_idle"));
		const UUAFSandboxStateTreeUXGraph* UXGraph = Cast<UUAFSandboxStateTreeUXGraph>(GraphEditor->GetCurrentGraph());
		if (const UUAFSandboxStateTreeUXGraphNode* SlideNode = UXGraph ? UXGraph->FindNode(FindStateByName(StateTree, "Slide Transition")) : nullptr)
		{
			GraphEditor->JumpToNode(SlideNode, false, false);
			Driver.PumpFor(1.5);
		}
		Driver.SaveWindowShots(TEXT("graph_framed_slide"));
		TestTrue(TEXT("Double-click frames the card"), FramedZoom > FitZoom + KINDA_SMALL_NUMBER || !FramedLocation.Equals(FitLocation, 1.0f));

		Driver.PressKey(EKeys::F);
		Driver.PumpFor(1.5);
		FVector2f RefitLocation;
		float RefitZoom = 1.0f;
		GraphEditor->GetViewLocation(RefitLocation, RefitZoom);
		AddInfo(FString::Printf(TEXT("Zoom after F %.3f"), RefitZoom));
		TestTrue(TEXT("F fits the whole graph"), RefitZoom < FramedZoom - KINDA_SMALL_NUMBER);
	}

	// Right-click a card: Add child state; then Delete removes it
	{
		const TArray<TObjectPtr<UStateTreeState>> ChildrenBefore = Locomotion->Children;
		Steps.Begin();
		Driver.Click(FindCard(Locomotion), FVector2D(0.5f, 0.02f), EKeys::RightMouseButton);
		if (Driver.PickMenuEntry(TEXT("Add child state"), false))
		{
			Steps.Check(TEXT("Context menu adds a child state"), [Locomotion, &ChildrenBefore]() { return Locomotion->Children.Num() == ChildrenBefore.Num() + 1; });
		}

		UStateTreeState* NewChild = nullptr;
		for (UStateTreeState* Child : Locomotion->Children)
		{
			NewChild = ChildrenBefore.Contains(Child) ? NewChild : Child;
		}
		if (TestNotNull(TEXT("New child exists"), NewChild))
		{
			Driver.Pump(4);
			const TSharedPtr<SWidget> NewCard = FindCard(NewChild);
			if (TestNotNull(TEXT("New child has a card"), NewCard.Get()))
			{
				Driver.Click(Driver.FindFirstTagged("UX.GraphHeader", NewCard));
				TestTrue(TEXT("New child selected"), ViewModel->IsSelected(NewChild));
				Steps.Begin();
				Driver.PressKey(EKeys::Delete);
				Steps.Check(TEXT("Delete removes the selected state"), [Locomotion, NewChild]() { return !Locomotion->Children.Contains(NewChild); });
			}
		}
	}

	Snapshot.Restore(*ViewModel);
	Driver.Pump(2);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FStateTreeOutlinerUXInteractionTest, Private::FStateTreeUXTestBase, "UAFSandboxStateTreeUX.Outliner.Interactions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FStateTreeOutlinerUXInteractionTest::RunTest(const FString& Parameters)
{
	using namespace Private;

	const FScopedTestAsset TestAsset(*this);
	UAnimNextStateTree* Asset = TestAsset.Get();
	if (Asset == nullptr)
	{
		return true;
	}
	if (!TestNotNull(TEXT("State Tree"), Asset->StateTree.Get()))
	{
		return false;
	}
	UStateTree& StateTree = *Asset->StateTree;
	const TSharedRef<FStateTreeViewModel> ViewModel = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>()->FindOrAddViewModel(&StateTree);
	UStateTreeState* IdleLoop = FindStateByName(StateTree, "Idle Loop");
	UStateTreeState* Locomotion = FindStateByName(StateTree, "Locomotion");
	if (IdleLoop == nullptr || IdleLoop->Parent == nullptr || Locomotion == nullptr)
	{
		AddError(TEXT("Test states exist"));
		return false;
	}
	UStateTreeState* IdleParent = IdleLoop->Parent;
	const FTreeSnapshot Snapshot(StateTree);

	FViewDriver Driver(*this);
	FStepChecker Steps(*this, Driver);
	const TSharedRef<SStateTreeOutlinerUX> Outliner = SNew(SStateTreeOutlinerUX, nullptr);
	Driver.OpenWidget(Outliner, TEXT("State Tree Outliner (UX) - automation"));
	Outliner->ShowStateTree(&StateTree);
	Driver.Pump(8);
	Driver.SaveWindowShots(TEXT("outliner_open"));

	auto FindRow = [&Driver](FName Name)
	{
		return Driver.FindFirstTagged(*FString::Printf(TEXT("UX.OutlinerRow.%s"), *Name.ToString()));
	};
	if (!TestNotNull(TEXT("Row for Idle Loop"), FindRow(IdleLoop->Name).Get()) || !TestNotNull(TEXT("Row for Locomotion"), FindRow(Locomotion->Name).Get()))
	{
		return false;
	}

	// Click selects; double-click centres the State Centric View
	Driver.Click(FindRow(IdleLoop->Name), FVector2D(0.9f, 0.5f));
	TestTrue(TEXT("Row click selects the state"), ViewModel->IsSelected(IdleLoop));
	Driver.DoubleClick(FindRow(Locomotion->Name), FVector2D(0.9f, 0.5f));
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	TestTrue(TEXT("Row double-click centres the state"), ViewModel->GetViewState() == Locomotion);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	// + New State beside the selection, named as it is added
	static const FName AddedName("UX Added State");
	auto FindAdded = [IdleParent](FName Name) -> UStateTreeState*
	{
		const TObjectPtr<UStateTreeState>* Found = IdleParent->Children.FindByPredicate([Name](const UStateTreeState* Child) { return Child && Child->Name == Name; });
		return Found ? Found->Get() : nullptr;
	};
	Driver.Click(FindRow(IdleLoop->Name), FVector2D(0.9f, 0.5f));
	const int32 SiblingsBefore = IdleParent->Children.Num();
	Steps.Begin();
	Driver.Click(Driver.FindFirstTagged("UX.OutlinerAdd"));
	if (Driver.PickMenuEntry(TEXT("New State")))
	{
		Driver.Pump(6);
		TestNotNull(TEXT("The new row opens for naming"), Driver.FindFirstTagged("UX.OutlinerRename").Get());
		Driver.TypeText(AddedName.ToString());
		Driver.PressKey(EKeys::Enter);
		Driver.Pump(4);
		TestEqual(TEXT("+ New State adds one state beside the selection"), IdleParent->Children.Num(), SiblingsBefore + 1);
		Steps.Check(TEXT("+ New State, named as it is added"), [&FindAdded]() { return FindAdded(AddedName) != nullptr; });
	}

	// F2 renames, G makes it a Group, Ctrl+D duplicates, a pill drag re-parents, Delete removes
	static const FName RenamedName("UX Renamed");
	UStateTreeState* Added = FindAdded(AddedName);
	if (TestNotNull(TEXT("Added state exists"), Added))
	{
		Driver.Click(FindRow(Added->Name), FVector2D(0.9f, 0.5f));
		Steps.Begin();
		Driver.PressKey(EKeys::F2);
		Driver.Pump(6);
		Driver.TypeText(RenamedName.ToString());
		Driver.PressKey(EKeys::Enter);
		Driver.Pump(4);
		Steps.Check(TEXT("F2 renames"), [Added]() { return Added->Name == RenamedName; });

		Driver.Click(FindRow(Added->Name), FVector2D(0.9f, 0.5f));
		const int32 TasksBeforeGroup = Added->Tasks.Num();
		Steps.Begin();
		Driver.PressKey(EKeys::G);
		Steps.Check(TEXT("G makes a Group by giving it a first child, keeping its tasks"), [Added, TasksBeforeGroup]()
		{
			return GetStateKind(*Added) == EStateKind::Group && Added->Children.Num() == 1 && Added->Type != EStateTreeStateType::Group && Added->Tasks.Num() == TasksBeforeGroup;
		});

		Driver.Pump(4);
		const TSharedPtr<SWidget> AddedPill = Driver.FindFirstTagged(*FString::Printf(TEXT("UX.Pill.%s"), *Added->Name.ToString()), FindRow(Added->Name));
		const TSharedPtr<SWidget> TargetRow = FindRow(Locomotion->Name);
		if (TestNotNull(TEXT("Pill in the added row"), AddedPill.Get()) && TestNotNull(TEXT("Locomotion row"), TargetRow.Get()) && Locomotion != IdleParent)
		{
			Steps.Begin();
			Driver.Drag(Driver.PointIn(AddedPill), Driver.PointIn(TargetRow, FVector2D(0.5f, 0.5f)));
			Steps.Check(TEXT("Drag a pill onto a Group row re-parents"), [Added, Locomotion]() { return Added->Parent == Locomotion; });
		}

		// A duplicate keeps the name, so from here rows are found by name and the state behind the click is read back
		Driver.Pump(4);
		UStateTreeState* AddedParent = Added->Parent;
		const int32 Before = AddedParent->Children.Num();
		Driver.Click(FindRow(Added->Name), FVector2D(0.9f, 0.5f));
		Steps.Begin();
		Driver.PressKey(EKeys::D, FModifierKeysState(false, false, true, false, false, false, false, false, false));
		Steps.Check(TEXT("Ctrl+D duplicates"), [AddedParent, Before]() { return AddedParent->Children.Num() == Before + 1; });

		Driver.Pump(4);
		Driver.Click(FindRow(Added->Name), FVector2D(0.9f, 0.5f));
		UStateTreeState* ToDelete = ViewModel->GetLastSelectedState();
		const bool bToDeleteSelected = ToDelete != nullptr && ViewModel->IsSelected(ToDelete) && ToDelete->Name == Added->Name;
		if (TestTrue(TEXT("A row named like the added state is selected before Delete"), bToDeleteSelected) && ToDelete != nullptr)
		{
			UStateTreeState* DeleteParent = ToDelete->Parent;
			Steps.Begin();
			Driver.PressKey(EKeys::Delete);
			Steps.Check(TEXT("Delete removes the state"), [ToDelete, DeleteParent]() { return !DeleteParent->Children.Contains(ToDelete); });
		}
	}

	Snapshot.Restore(*ViewModel);
	Driver.Pump(2);
	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
