// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintSession.h"

#include "Components/MeshComponent.h"
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"

namespace UE::MeshPaintingCore
{
	FMeshPaintSession::FMeshPaintSession()
	{
		check(IsInGameThread());
	}

	FMeshPaintSession::~FMeshPaintSession()
	{
		check(IsInGameThread());
		// States may still use the adapters, so they go first.
		States.Empty();
	}

	void FMeshPaintSession::SetComponents(TConstArrayView<UMeshComponent*> InComponents)
	{
		Components.Reset(InComponents.Num());
		for (UMeshComponent* Component : InComponents)
		{
			if (IsValid(Component))
			{
				Components.AddUnique(Component);
			}
		}
	}

	TArray<UMeshComponent*> FMeshPaintSession::GetComponents() const
	{
		TArray<UMeshComponent*> ValidComponents;
		ValidComponents.Reserve(Components.Num());
		for (TWeakObjectPtr<UMeshComponent> const& Component : Components)
		{
			if (UMeshComponent* ValidComponent = Component.Get())
			{
				ValidComponents.Add(ValidComponent);
			}
		}
		return ValidComponents;
	}

	void FMeshPaintSession::Tick()
	{
		for (TPair<FName, TUniquePtr<IMeshPaintSessionState>> const& State : States)
		{
			State.Value->Tick();
		}
	}

	void FMeshPaintSession::Reset()
	{
		check(IsInGameThread());
		// States may still use the adapters, so they go first.
		States.Empty();
		AdapterCache.Reset();
		BrushAlphaCache = Private::FBrushAlphaCache();
		Components.Reset();
		SeamGutterTexels = GDefaultSeamGutterTexels;
	}

	void FMeshPaintSession::InvalidateGeometry()
	{
		AdapterCache.Reset();
		for (TPair<FName, TUniquePtr<IMeshPaintSessionState>> const& State : States)
		{
			State.Value->OnGeometryInvalidated();
		}
	}

	void FMeshPaintSession::ReleasePaintTexture(UTexture const* InTexture)
	{
		for (TPair<FName, TUniquePtr<IMeshPaintSessionState>> const& State : States)
		{
			State.Value->OnPaintTextureReleased(InTexture);
		}
	}

	UTexture* FMeshPaintSession::FindPreviewTexture(UTexture const* InPaintTexture) const
	{
		for (TPair<FName, TUniquePtr<IMeshPaintSessionState>> const& State : States)
		{
			if (UTexture* PreviewTexture = State.Value->FindPreviewTexture(InPaintTexture))
			{
				return PreviewTexture;
			}
		}
		return nullptr;
	}

	Private::FAdapterCache& FMeshPaintSession::GetAdapterCache()
	{
		return AdapterCache;
	}

	IMeshPaintSessionState* FMeshPaintSession::FindState(const FName InKey) const
	{
		TUniquePtr<IMeshPaintSessionState> const* State = States.Find(InKey);
		return (State != nullptr) ? State->Get() : nullptr;
	}

	IMeshPaintSessionState& FMeshPaintSession::AddState(const FName InKey, TUniquePtr<IMeshPaintSessionState> InState)
	{
		check(InState.IsValid());
		check(!States.Contains(InKey));
		return *States.Add(InKey, MoveTemp(InState));
	}

	void FMeshPaintSession::SetSeamGutterTexels(const int32 InTexels)
	{
		SeamGutterTexels = FMath::Clamp(InTexels, 0, GMaxSeamGutterTexels);
	}

	int32 FMeshPaintSession::GetSeamGutterTexels() const
	{
		return SeamGutterTexels;
	}

	TSharedPtr<const FMeshPaintBrushAlpha> FMeshPaintSession::FindOrAddBrushAlpha(UTexture2D const* InTexture)
	{
		return BrushAlphaCache.FindOrAdd(InTexture);
	}
}
