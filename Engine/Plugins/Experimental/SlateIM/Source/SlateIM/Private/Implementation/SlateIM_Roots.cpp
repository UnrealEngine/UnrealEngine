// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateIM.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/SlateIMManager.h"
#include "Roots/SlateIMExposedRoot.h"
#include "Roots/SlateIMViewportRoot.h"
#include "Roots/SlateIMWindowRoot.h"

#if WITH_ENGINE
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#endif

namespace SlateIM
{
	bool BeginWindowRoot(FName UniqueName, const FStringView& WindowTitle, FVector2f WindowSize, bool bShouldReopen)
	{
		if (!FSlateIMManager::Get().CanUpdateSlateIM())
		{
			return false;
		}

		bool bNeedsCreate = true;

		FRootNode* RootNode = FSlateIMManager::Get().FindRoot<FSlateIMWindowRoot>(UniqueName);
		if (RootNode)
		{
			// Window existed and was destroyed and needs to be reopened if requested
			bNeedsCreate = !RootNode->RootWidget.IsValid() && bShouldReopen;

			RootNode->RootState = RootNode->RootWidget->IsVisible();
		}

		if (bNeedsCreate)
		{
			// TODO - Save and restore window size and position, mapped to UniqueName
			TSharedRef<SWindow> NewWindowWidget
				= SNew(SWindow)
				.Title(FText::FromStringView(WindowTitle))
				.ClientSize(WindowSize);

			FSlateApplication::Get().AddWindow(NewWindowWidget);

			TSharedRef<FSlateIMWindowRoot> NewRoot = MakeShared<FSlateIMWindowRoot>(NewWindowWidget);

			if (RootNode)
			{
				RootNode->RootWidget = NewRoot;
				RootNode->RootState = true;
			}
			else
			{
				RootNode = &FSlateIMManager::Get().AddRoot(UniqueName, NewRoot);
			}

			RootNode->RootWidget->UpdateRoot(WindowTitle, FVector2f::ZeroVector, WindowSize);
		}
		else if (RootNode->RootState)
		{
			RootNode->RootWidget->UpdateRoot(WindowTitle, FVector2f::ZeroVector, WindowSize);
		}

		FSlateIMManager::Get().BeginRoot(UniqueName);

		return RootNode->RootState;
	}

#if WITH_ENGINE
	bool BeginViewportRoot(FName UniqueName, UGameViewportClient* ViewportClient)
	{
		if (!FSlateIMManager::Get().CanUpdateSlateIM())
		{
			return false;
		}
		
		bool bNeedsCreate = true;

		FRootNode* ViewportRoot = FSlateIMManager::Get().FindRoot<FSlateIMViewportRoot>(UniqueName);
		if (ViewportRoot)
		{
			const bool bIsValidRoot = ViewportRoot->RootWidget.IsValid() && StaticCastSharedPtr<FSlateIMViewportRoot>(ViewportRoot->RootWidget)->GameViewport == ViewportClient;
			bNeedsCreate = !bIsValidRoot;

			ViewportRoot->RootState = bIsValidRoot;
		}

		if (bNeedsCreate)
		{
			TSharedRef<FSlateIMViewportRoot> NewRoot = MakeShared<FSlateIMViewportRoot>(ViewportClient);

			NewRoot->UpdateRoot(FStringView(), FVector2f::ZeroVector, FVector2f::ZeroVector);
			ViewportRoot = &FSlateIMManager::Get().AddRoot(UniqueName, NewRoot);
		}

		FSlateIMManager::Get().BeginRoot(UniqueName);

		return ViewportRoot->RootState;
	}

	bool BeginViewportRoot(FName UniqueName, ULocalPlayer* LocalPlayer)
	{
		if (!FSlateIMManager::Get().CanUpdateSlateIM())
		{
			return false;
		}
		
		bool bNeedsCreate = true;

		FRootNode* ViewportRoot = FSlateIMManager::Get().FindRoot<FSlateIMViewportRoot>(UniqueName);
		if (ViewportRoot)
		{
			const bool bIsValidRoot = ViewportRoot->RootWidget.IsValid() && StaticCastSharedPtr<FSlateIMViewportRoot>(ViewportRoot->RootWidget)->LocalPlayer == LocalPlayer;
			bNeedsCreate = !bIsValidRoot;

			ViewportRoot->RootState = bIsValidRoot;
		}

		if (bNeedsCreate)
		{
			TSharedRef<FSlateIMViewportRoot> NewRoot = MakeShared<FSlateIMViewportRoot>(LocalPlayer);

			NewRoot->UpdateRoot(FStringView(), FVector2f::ZeroVector, FVector2f::ZeroVector);
			ViewportRoot = &FSlateIMManager::Get().AddRoot(UniqueName, NewRoot);
		}

		FSlateIMManager::Get().BeginRoot(UniqueName);

		return ViewportRoot->RootState;
	}

#if WITH_EDITOR
	bool BeginViewportRoot(FName UniqueName, TSharedPtr<IAssetViewport> AssetViewport, FVector2f Offset, FVector2f NormalizedSize)
	{
		if (!FSlateIMManager::Get().CanUpdateSlateIM())
		{
			return false;
		}
		
		bool bNeedsCreate = true;

		FRootNode* ViewportRoot = FSlateIMManager::Get().FindRoot<FSlateIMViewportRoot>(UniqueName);
		if (ViewportRoot)
		{
			const bool bIsValidRoot = ViewportRoot->RootWidget.IsValid() && StaticCastSharedPtr<FSlateIMViewportRoot>(ViewportRoot->RootWidget)->AssetViewport == AssetViewport;
			bNeedsCreate = !bIsValidRoot;

			ViewportRoot->RootState = bIsValidRoot;
		}

		if (bNeedsCreate)
		{
			TSharedRef<FSlateIMViewportRoot> NewRoot = MakeShared<FSlateIMViewportRoot>(AssetViewport);

			NewRoot->UpdateRoot(FStringView(), Offset, NormalizedSize);
			ViewportRoot = &FSlateIMManager::Get().AddRoot(UniqueName, NewRoot);
		}
		else if (ViewportRoot->RootState)
		{
			ViewportRoot->RootWidget->UpdateRoot(FStringView(), Offset, NormalizedSize);
		}

		FSlateIMManager::Get().BeginRoot(UniqueName);

		return ViewportRoot->RootState;
	}
#endif // WITH_EDITOR

#endif // WITH_ENGINE

	bool BeginExposedRoot(FName UniqueName, TSharedPtr<SWidget>& OutSlateIMWidget)
	{
		if (!FSlateIMManager::Get().CanUpdateSlateIM())
		{
			return false;
		}
		
		bool bNeedsCreate = true;
		
		FRootNode* ExistingRoot = FSlateIMManager::Get().FindRoot<FSlateIMExposedRoot>(UniqueName);
		if (ExistingRoot)
		{
			ExistingRoot->RootState = ExistingRoot->RootWidget.IsValid();
			bNeedsCreate = !ExistingRoot->RootWidget.IsValid();
		}
		
		if (bNeedsCreate)
		{
			TSharedRef<FSlateIMExposedRoot> NewRoot = MakeShared<FSlateIMExposedRoot>();
			NewRoot->UpdateRoot(FStringView(), FVector2f::ZeroVector, FVector2f::UnitVector);
			ExistingRoot = &FSlateIMManager::Get().AddRoot(UniqueName, NewRoot);
			OutSlateIMWidget = NewRoot->GetExposedWidget();
		}
		else if (TSharedPtr<FSlateIMExposedRoot> ExposedRoot = StaticCastSharedPtr<FSlateIMExposedRoot>(ExistingRoot->RootWidget))
		{
			OutSlateIMWidget = ExposedRoot->GetExposedWidget();
		}

		FSlateIMManager::Get().BeginRoot(UniqueName);
		
		return ExistingRoot->RootState;
	}

	void EndRoot()
	{
		FSlateIMManager::Get().EndRoot();
	}
}
