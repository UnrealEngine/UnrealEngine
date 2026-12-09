// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/ScopedSlowTask.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Framework/Application/SlateApplication.h"
#include <atomic>

/**
 * RAII progress reporter that works in both editor and standalone.
 * Editor: FScopedSlowTask (modal dialog with cancel).
 * Standalone: modal SWindow with SProgressBar.
 */
class FScopedProgressTask
{
public:
	FScopedProgressTask(float InTotalWork, const FText& InDescription, bool bInSilent = false)
		: TotalWork(FMath::Max(InTotalWork, 1.f))
		, CompletedWork(0.f)
		, Description(InDescription)
		, bCancelRequested(false)
		, bSilent(bInSilent)
	{
		if (bSilent)
		{
			return;
		}

		GetActiveCount().fetch_add(1, std::memory_order_relaxed);

		if (GIsEditor)
		{
			SlowTask = MakeUnique<FScopedSlowTask>(TotalWork, InDescription);
			SlowTask->MakeDialog(true);
		}
		// Headless runs have no window to show progress over.
		else if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetTopLevelWindows().Num() > 0)
		{
			ProgressWindow = SNew(SWindow)
				.Title(InDescription)
				.ClientSize(FVector2f(400.f, 110.f))
				.IsTopmostWindow(true)
				.SupportsMinimize(false)
				.SupportsMaximize(false)
				.SizingRule(ESizingRule::FixedSize)
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(12.f, 12.f, 12.f, 4.f)
					[
						SAssignNew(StatusText, STextBlock)
						.Text(InDescription)
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(12.f, 4.f, 12.f, 4.f)
					[
						SAssignNew(ProgressBar, SProgressBar)
						.Percent(0.f)
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					.Padding(12.f, 4.f, 12.f, 8.f)
					[
						static_cast<TSharedRef<SWidget>>(
							SNew(SButton)
							.Text(NSLOCTEXT("ShaderAuditProgress", "Cancel", "Cancel"))
							.OnClicked_Lambda([this]()
							{
								bCancelRequested = true;
								return FReply::Handled();
							}))
					]
				];

			FSlateApplication::Get().AddWindow(ProgressWindow.ToSharedRef());
		}
	}

	~FScopedProgressTask()
	{
		if (!bSilent)
		{
			GetActiveCount().fetch_sub(1, std::memory_order_relaxed);
		}
		if (ProgressWindow.IsValid())
		{
			ProgressWindow->RequestDestroyWindow();
			ProgressWindow.Reset();
		}
	}

	FScopedProgressTask(const FScopedProgressTask&) = delete;
	FScopedProgressTask& operator=(const FScopedProgressTask&) = delete;
	FScopedProgressTask(FScopedProgressTask&&) = delete;
	FScopedProgressTask& operator=(FScopedProgressTask&&) = delete;

	/** True while a non-silent task in any module may pump Slate, so UI callbacks can re-enter. */
	static bool IsAnyActive()
	{
		return GetActiveCount().load(std::memory_order_relaxed) > 0;
	}

	void EnterProgressFrame(float Work = 1.f, const FText& Text = FText())
	{
		CompletedWork += Work;

		if (SlowTask)
		{
			SlowTask->EnterProgressFrame(Work, Text);
		}
		else if (ProgressWindow.IsValid())
		{
			float Fraction = FMath::Clamp(CompletedWork / TotalWork, 0.f, 1.f);
			ProgressBar->SetPercent(Fraction);
			if (!Text.IsEmpty())
			{
				StatusText->SetText(Text);
			}
			FSlateApplication::Get().Tick();
		}
	}

	bool ShouldCancel() const
	{
		if (SlowTask)
		{
			return SlowTask->ShouldCancel();
		}
		return bCancelRequested;
	}

private:
	/** Defined in ShaderAuditCore so that every module shares one counter. */
	SHADERAUDITCORE_API static std::atomic<int32>& GetActiveCount();

	float TotalWork;
	float CompletedWork;
	FText Description;
	bool bCancelRequested;
	bool bSilent;
	TUniquePtr<FScopedSlowTask> SlowTask;
	TSharedPtr<SWindow> ProgressWindow;
	TSharedPtr<SProgressBar> ProgressBar;
	TSharedPtr<STextBlock> StatusText;
};
