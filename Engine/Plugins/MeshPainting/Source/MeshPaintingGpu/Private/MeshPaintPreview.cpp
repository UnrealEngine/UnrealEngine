// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintPreview.h"

#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Math/Box2D.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPositionSource.h"
#include "UObject/Package.h"
#include "VT/VirtualTextureAdapter.h"
#include "VT/VirtualTextureBuildSettings.h"
#include "RenderCooker/TextureBuildData.h"

namespace UE::MeshPaintingGpu
{
	namespace Private
	{
		/** Shows a preview texture on one component, through its mesh paint texture override. */
		class FMeshPaintComponentBinding final : public IMeshPaintPreviewBinding
		{
		public:
			explicit FMeshPaintComponentBinding(UMeshComponent* InComponent)
				: Component(InComponent)
			{
			}

			virtual void Apply(UTexture* InPreviewTexture) override
			{
				if (UMeshComponent* MeshComponent = Component.Get())
				{
					MeshComponent->SetMeshPaintTextureOverride(InPreviewTexture);
					AppliedTexture = InPreviewTexture;
				}
			}

			virtual void Remove() override
			{
				// Only take down what this binding put up. Another tool may have set its own override since.
				// A destroyed component is cleaned too: it is not collected yet, and an undo of its deletion brings it back
				// as it is, with nothing left to remove the override.
				UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component.Get(/*bEvenIfGarbage*/ true));
				if (StaticMeshComponent != nullptr && StaticMeshComponent->MeshPaintTextureOverride == AppliedTexture.Get())
				{
					StaticMeshComponent->SetMeshPaintTextureOverride(nullptr);
				}
				AppliedTexture.Reset();
			}

			virtual bool IsStillValid(UTexture const* InPaintTexture) const override
			{
				UMeshComponent const* MeshComponent = Component.Get();
				return MeshComponent != nullptr && MeshComponent->GetMeshPaintTexture() == InPaintTexture;
			}

			virtual bool NeedsReapply(UTexture const* InPreviewTexture) const override
			{
				UStaticMeshComponent const* StaticMeshComponent = Cast<UStaticMeshComponent>(Component.Get());
				return StaticMeshComponent != nullptr && StaticMeshComponent->MeshPaintTextureOverride != InPreviewTexture;
			}

			virtual bool IsForComponent(UMeshComponent const* InComponent) const override
			{
				return Component.Get() == InComponent;
			}

		private:
			TWeakObjectPtr<UMeshComponent> Component;
			TWeakObjectPtr<UTexture> AppliedTexture;
		};
	}

	const FName FMeshPaintPreviewState::StateName(TEXT("MeshPaintGpuPreview"));

	FMeshPaintPreviewState& FMeshPaintPreviewState::FindOrAdd(UE::MeshPaintingCore::FMeshPaintSession& InOutSession)
	{
		if (UE::MeshPaintingCore::IMeshPaintSessionState* State = InOutSession.FindState(StateName))
		{
			return static_cast<FMeshPaintPreviewState&>(*State);
		}
		return static_cast<FMeshPaintPreviewState&>(InOutSession.AddState(StateName, MakeUnique<FMeshPaintPreviewState>(InOutSession)));
	}

	FMeshPaintPreviewState::FMeshPaintPreviewState(UE::MeshPaintingCore::FMeshPaintSession& InSession)
		: Session(InSession)
	{
	}

	FMeshPaintPreviewState::~FMeshPaintPreviewState()
	{
		while (!Previews.IsEmpty())
		{
			RemovePreview(Previews.Num() - 1);
		}
	}

	FMeshPaintPreviewState::FPreview* FMeshPaintPreviewState::FindPreview(UTexture const* InPaintTexture)
	{
		return Previews.FindByPredicate([InPaintTexture](FPreview const& InPreview)
		{
			return InPreview.PaintTexture.Get() == InPaintTexture;
		});
	}

	UTexture* FMeshPaintPreviewState::GetPreviewTexture(FPreview const& InPreview) const
	{
		if (InPreview.WorkingTexture->PreviewAdapter != nullptr)
		{
			return InPreview.WorkingTexture->PreviewAdapter;
		}
		return InPreview.WorkingTexture->RenderTarget.Get();
	}

	void FMeshPaintPreviewState::CreatePreviewTexture(FPreview& InOutPreview)
	{
		UTexture* PaintTexture = InOutPreview.PaintTexture.Get();
		InOutPreview.RenderTarget = InOutPreview.WorkingTexture->RenderTarget.Get();
		InOutPreview.WorkingTexture->PreviewAdapter = nullptr;

		if (PaintTexture != nullptr)
		{
			// Whether the texture is virtual textured, and in which format, is only known once it is built.
			PaintTexture->BlockOnAnyAsyncBuild();
		}

		if (PaintTexture != nullptr && PaintTexture->IsCurrentlyVirtualTextured())
		{
			// A material that samples a virtual texture can't sample a render target. The adapter presents the render target
			// as a virtual texture with the layout of the paint texture, so it lands in the same virtual texture space.
			FVirtualTextureBuildSettings BuildSettings;
			PaintTexture->GetVirtualTextureBuildSettings(BuildSettings);

			UVirtualTextureAdapter* Adapter = NewObject<UVirtualTextureAdapter>(GetTransientPackage(), NAME_None, RF_Transient);
			Adapter->Texture = InOutPreview.WorkingTexture->RenderTarget.Get();
			Adapter->OverrideWithTextureFormat = Cast<UTexture2D>(PaintTexture);
			Adapter->bUseDefaultTileSizes = false;
			Adapter->TileSize = BuildSettings.TileSize;
			Adapter->TileBorderSize = BuildSettings.TileBorderSize;
			Adapter->UpdateResource();
			InOutPreview.WorkingTexture->PreviewAdapter = Adapter;

			// The flush acquires the adapter's virtual texture. It has to happen before a component uses the adapter, or the
			// first use would allocate it from the render thread and take over the shared mesh paint page table.
			FlushAll(InOutPreview);
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "Preview of %ls through %ls.", *GetPathNameSafe(PaintTexture), (InOutPreview.WorkingTexture->PreviewAdapter != nullptr) ? TEXT("a virtual texture adapter") : TEXT("its render target"));
	}

	void FMeshPaintPreviewState::BindComponents(FPreview& InOutPreview)
	{
		UTexture* PaintTexture = InOutPreview.PaintTexture.Get();
		UTexture* PreviewTexture = GetPreviewTexture(InOutPreview);
		// Every component of the session that shows the texture, not only the ones a dab reached: a shared texture would
		// otherwise look painted on some components and not on others until the stroke ends.
		for (UMeshComponent* Component : Session.GetComponents())
		{
			if (Component->GetMeshPaintTexture() != PaintTexture)
			{
				continue;
			}
			const bool bAlreadyBound = InOutPreview.Bindings.ContainsByPredicate([Component](TUniquePtr<IMeshPaintPreviewBinding> const& InBinding)
			{
				return InBinding->IsForComponent(Component);
			});
			if (bAlreadyBound)
			{
				continue;
			}

			TUniquePtr<IMeshPaintPreviewBinding>& Binding = InOutPreview.Bindings.Emplace_GetRef(MakeUnique<Private::FMeshPaintComponentBinding>(Component));
			Binding->Apply(PreviewTexture);
		}
	}

	void FMeshPaintPreviewState::RemovePreview(const int32 InPreviewIndex)
	{
		FPreview& Preview = Previews[InPreviewIndex];
		for (TUniquePtr<IMeshPaintPreviewBinding> const& Binding : Preview.Bindings)
		{
			Binding->Remove();
		}
		// Without the subsystem the editor is shutting down, and the working texture went with it.
		if (UMeshPaintGpuSubsystem::Get() != nullptr && --Preview.WorkingTexture->HoldCount == 0)
		{
			Preview.WorkingTexture->PreviewAdapter = nullptr;
		}
		Previews.RemoveAt(InPreviewIndex);
		UpdatePlaceholderTexture();
	}

	void FMeshPaintPreviewState::FlushTiles(FPreview const& InPreview, TBitArray<> const& InTiles) const
	{
		if (InPreview.WorkingTexture->PreviewAdapter == nullptr)
		{
			return;
		}

		const FIntPoint Size = InPreview.WorkingTexture->Size;
		// The pages of the adapter, as its render resource clamps and aligns the size it was given.
		const int32 PageSize = FVirtualTextureBuildSettings::ClampAndAlignTileSize(InPreview.WorkingTexture->PreviewAdapter->TileSize);
		// The virtual texture system grows each resident page by its border, at the page's mip, before testing it against the
		// flushed rectangle, and evicts pages of every mip. A page whose border reaches a painted tile is flushed without
		// growing the rectangle here.
		constexpr int32 BorderTexels = 0;
		TArray<FIntRect> Rects;
		BuildPageFlushRects(InTiles, Size, GAtlasTileSize, PageSize, BorderTexels, Rects);
		if (Rects.IsEmpty())
		{
			return;
		}

		// On a layout of many small islands the painted tiles are scattered, and a single rectangle around them would re-produce
		// nearly every page of the texture on each update.
		const FVector2f InvSize(1.0f / (float)Size.X, 1.0f / (float)Size.Y);
		for (FIntRect const& Rect : Rects)
		{
			InPreview.WorkingTexture->PreviewAdapter->Flush(FBox2f(FVector2f(Rect.Min) * InvSize, FVector2f(Rect.Max) * InvSize));
		}

		if (UE_LOG_ACTIVE(LogMeshPaintGpu, Verbose))
		{
			const int32 PageBorder = FVirtualTextureBuildSettings::ClampAndAlignTileBorderSize(InPreview.WorkingTexture->PreviewAdapter->TileBorderSize);
			// The floor of the pages re-produced: the pages that hold a painted tile. The rest is the cost of the page borders
			// and of merging.
			const int32 NumTilesPerRow = FMath::DivideAndRoundUp(Size.X, GAtlasTileSize);
			const int32 NumPagesPerRow = FMath::DivideAndRoundUp(Size.X, PageSize);
			TSet<int32> PaintedPages;
			for (TConstSetBitIterator<> TileIt(InTiles); TileIt; ++TileIt)
			{
				const FIntPoint TileOrigin((TileIt.GetIndex() % NumTilesPerRow) * GAtlasTileSize, (TileIt.GetIndex() / NumTilesPerRow) * GAtlasTileSize);
				const FIntPoint TileLast(FMath::Min(TileOrigin.X + GAtlasTileSize, Size.X) - 1, FMath::Min(TileOrigin.Y + GAtlasTileSize, Size.Y) - 1);
				for (int32 PageY = TileOrigin.Y / PageSize; PageY <= TileLast.Y / PageSize; ++PageY)
				{
					for (int32 PageX = TileOrigin.X / PageSize; PageX <= TileLast.X / PageSize; ++PageX)
					{
						PaintedPages.Add(PageX + PageY * NumPagesPerRow);
					}
				}
			}
			UE_LOGF(LogMeshPaintGpu, Verbose, "Preview of %ls: %d flushes re-produce %d pages at mip 0, %d pages hold painted tiles, of its %d pages.", *GetPathNameSafe(InPreview.PaintTexture.Get()), Rects.Num(),
				CountPagesReproducedByFlush(Rects, Size, PageSize, PageBorder), PaintedPages.Num(), FMath::DivideAndRoundUp(Size.X, PageSize) * FMath::DivideAndRoundUp(Size.Y, PageSize));
		}
	}

	void FMeshPaintPreviewState::FlushAll(FPreview const& InPreview) const
	{
		if (InPreview.WorkingTexture->PreviewAdapter != nullptr)
		{
			InPreview.WorkingTexture->PreviewAdapter->Flush(FBox2f(FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f)));
		}
	}

	void FMeshPaintPreviewState::UpdatePlaceholderTexture()
	{
		const bool bNeedsPlaceholder = !Previews.IsEmpty();
		if (bNeedsPlaceholder == bHoldsPlaceholder)
		{
			return;
		}
		bHoldsPlaceholder = bNeedsPlaceholder;

		UMeshPaintGpuSubsystem* GpuSubsystem = UMeshPaintGpuSubsystem::Get();
		if (GpuSubsystem == nullptr)
		{
			return;
		}
		if (bNeedsPlaceholder)
		{
			GpuSubsystem->AcquirePlaceholderTexture();
		}
		else
		{
			GpuSubsystem->ReleasePlaceholderTexture();
		}
	}

	void FMeshPaintPreviewState::Show(FGpuWorkingTexture& InOutWorkingTexture, TBitArray<> const& InTiles)
	{
		UTexture* PaintTexture = InOutWorkingTexture.Texture.Get();
		if (PaintTexture == nullptr)
		{
			return;
		}

		FPreview* Preview = FindPreview(PaintTexture);
		if (Preview == nullptr)
		{
			Preview = &Previews.AddDefaulted_GetRef();
			Preview->PaintTexture = PaintTexture;
			Preview->WorkingTexture = &InOutWorkingTexture;
			++InOutWorkingTexture.HoldCount;
			UpdatePlaceholderTexture();
			CreatePreviewTexture(*Preview);
			Preview->ShownSourceId = InOutWorkingTexture.SourceId;
		}

		BindComponents(*Preview);
		FlushTiles(*Preview, InTiles);
	}

	void FMeshPaintPreviewState::Refresh(FGpuWorkingTexture const& InWorkingTexture, TBitArray<> const& InTiles)
	{
		if (FPreview* Preview = FindPreview(InWorkingTexture.Texture.Get()))
		{
			FlushTiles(*Preview, InTiles);
			// A commit gives the texture a new source id, and these tiles are all that changed with it.
			Preview->ShownSourceId = InWorkingTexture.SourceId;
		}
	}

	void FMeshPaintPreviewState::Tick()
	{
		UMeshPaintGpuSubsystem* GpuSubsystem = UMeshPaintGpuSubsystem::Get();
		if (GpuSubsystem == nullptr)
		{
			return;
		}
		UMeshPaintGpuSubsystem& GpuSession = *GpuSubsystem;
		for (int32 PreviewIndex = Previews.Num() - 1; PreviewIndex >= 0; --PreviewIndex)
		{
			FPreview& Preview = Previews[PreviewIndex];
			UTexture* PaintTexture = Preview.PaintTexture.Get();
			if (PaintTexture == nullptr)
			{
				RemovePreview(PreviewIndex);
				continue;
			}

			// While a stroke paints the texture, the working copy is the stroke's. It is brought in line when the stroke ends.
			const bool bInUseByStroke = Preview.WorkingTexture->UseCount > 0;

			// The paint texture changed behind the session's back: an undo, a paste, another tool.
			if (!bInUseByStroke && (Preview.WorkingTexture->bStale || PaintTexture->GetPartial<FTextureBuildData>().Source.GetId() != Preview.WorkingTexture->SourceId))
			{
				if (FGpuWorkingTexture* Refreshed = GpuSession.AcquireWorkingTexture(PaintTexture))
				{
					GpuSession.ReleaseWorkingTexture(Refreshed);
				}
				else
				{
					// It can't be decoded any more, there is nothing to show.
					RemovePreview(PreviewIndex);
					continue;
				}
			}

			// The working copy changed without this preview drawing it: the refresh above, or a stroke made without the
			// session, such as a scripted one.
			if (!bInUseByStroke && Preview.WorkingTexture->SourceId != Preview.ShownSourceId)
			{
				FlushAll(Preview);
				Preview.ShownSourceId = Preview.WorkingTexture->SourceId;
			}

			// The render target was made again, for a new size or format. The adapter reads the old one.
			if (Preview.RenderTarget.Get() != Preview.WorkingTexture->RenderTarget.Get())
			{
				CreatePreviewTexture(Preview);
				for (TUniquePtr<IMeshPaintPreviewBinding> const& Binding : Preview.Bindings)
				{
					Binding->Apply(GetPreviewTexture(Preview));
				}
			}

			UTexture* PreviewTexture = GetPreviewTexture(Preview);
			for (int32 BindingIndex = Preview.Bindings.Num() - 1; BindingIndex >= 0; --BindingIndex)
			{
				IMeshPaintPreviewBinding& Binding = *Preview.Bindings[BindingIndex];
				if (!Binding.IsStillValid(PaintTexture))
				{
					Binding.Remove();
					Preview.Bindings.RemoveAt(BindingIndex);
				}
				else if (Binding.NeedsReapply(PreviewTexture))
				{
					Binding.Apply(PreviewTexture);
				}
			}
			BindComponents(Preview);
		}
	}

	int32 FMeshPaintPreviewState::GetNumPreviews() const
	{
		return Previews.Num();
	}

	UTexture* FMeshPaintPreviewState::GetPlaceholderTexture() const
	{
		UMeshPaintGpuSubsystem const* GpuSubsystem = UMeshPaintGpuSubsystem::Get();
		return (bHoldsPlaceholder && GpuSubsystem != nullptr) ? GpuSubsystem->GetPlaceholderTexture() : nullptr;
	}
}
