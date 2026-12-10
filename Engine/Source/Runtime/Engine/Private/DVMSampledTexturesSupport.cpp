// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugViewModeHelpers.h"

#if WITH_DEBUG_VIEW_MODES

#include "Async/Mutex.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Debug/DebugDrawService.h"
#include "DebugViewModeParameters.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "HAL/PlatformTime.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/ScopeLock.h"
#include "RenderGraphResources.h"
#include "RenderingThread.h"
#include "RenderRequest.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "SceneView.h"
#include "TextureResource.h"

namespace UE::DebugViewModes::SampledTextures
{
	namespace
	{
		const FName Endpoint(TEXT("MetaPass.SampledTextures"));
		const FName FeedbackOutput(TEXT("Feedback"));

		/** What the drawer shows: the material drawn nearest at the picked pixel and the textures it sampled there. */
		struct FPickResult
		{
			FName MaterialName;
			TArray<TWeakObjectPtr<UTexture>> Textures;
			double Time = -1.0;
		};

		/**
		 * Reads back the feedback buffer of one response at a time; responses arriving while one is read back are dropped.
		 * Shared with the rendering thread, which does the readback, so it outlives the drawer.
		 */
		class FReadback
		{
		public:
			/** Rendering thread. */
			void Update(FRHICommandListImmediate& RHICmdList, Renderer::Requests::FResponseHandle&& Response)
			{
				if (Readback && Readback->IsReady())
				{
					Decode();
				}

				if (bInFlight || !Response || Response->ResultCode != Renderer::Requests::EResultCode::Ok)
				{
					return;
				}

				const Renderer::Requests::FResponseBuffer* Feedback = Response->Buffers.FindByPredicate(
					[](const Renderer::Requests::FResponseBuffer& Buffer) { return Buffer.Name == FeedbackOutput; });
				const FSampledTexturesResponseData* Data = Response->Data.GetPtr<FSampledTexturesResponseData>();
				if (!Feedback || !Feedback->Buffer || !Data)
				{
					return;
				}

				if (!Readback)
				{
					Readback = MakeUnique<FRHIGPUBufferReadback>(TEXT("SampledTexturesFeedbackReadback"));
				}

				// Read back from the GPU that drew the view, which Lock then maps. The response's buffers are exported for shader reads.
				SCOPED_GPU_MASK(RHICmdList, FRHIGPUMask::FromIndex(Data->GPUIndex));
				FRHIBuffer* Buffer = Feedback->Buffer->GetRHI();
				RHICmdList.Transition(FRHITransitionInfo(Buffer, ERHIAccess::SRVMask, ERHIAccess::CopySrc));
				Readback->EnqueueCopy(RHICmdList, Buffer, FeedbackNumWords * sizeof(uint32));
				RHICmdList.Transition(FRHITransitionInfo(Buffer, ERHIAccess::CopySrc, ERHIAccess::SRVMask));

				PendingData = *Data;
				bInFlight = true;
			}

			/** Game thread. */
			FPickResult GetResult()
			{
				UE::TScopeLock Lock(ResultMutex);
				return Result;
			}

		private:
			void Decode()
			{
				if (!bInFlight)
				{
					return;
				}

				const FSampledTexturesResponseData Data = MoveTemp(PendingData);
				PendingData = {};
				bInFlight = false;

				const uint32* Words = static_cast<const uint32*>(Readback->Lock(FeedbackNumWords * sizeof(uint32)));
				if (!Words)
				{
					// Keeps the previous result
					return;
				}

				FPickResult NewResult;
				NewResult.Time = FPlatformTime::Seconds();

				const TConstArrayView<uint32> Feedback(Words, FeedbackNumWords);
				const int32 MaterialIndex = UnpackMaterialIndex(Feedback);
				if (Data.Materials.IsValidIndex(MaterialIndex))
				{
					const FSampledTexturesMaterial& Material = Data.Materials[MaterialIndex];
					NewResult.MaterialName = Material.MaterialName;
					for (const FSampledTexturesTexture& Texture : Material.Textures)
					{
						if (UnpackIsTextureSampled(Feedback, Texture.Register))
						{
							NewResult.Textures.Add(Texture.Texture);
						}
					}
				}
				Readback->Unlock();

				UE::TScopeLock Lock(ResultMutex);
				Result = MoveTemp(NewResult);
			}

			TUniquePtr<FRHIGPUBufferReadback> Readback;
			FSampledTexturesResponseData PendingData;
			bool bInFlight = false;

			UE::FMutex ResultMutex;
			FPickResult Result;
		};

		/** Requests MetaPass.SampledTextures for the viewport's renders, and lists the textures sampled at the picked pixel. */
		class FDrawer : public IDebugDrawer
		{
		public:
			FDrawer()
			{
				Request->Endpoint = Endpoint;
				Request->AcceptedAccess = ERenderEndpointAccess::Internal;
				Request->CreateDefaultResponsePool();
			}

			virtual void Setup(FSceneViewFamily& ViewFamily) override
			{
				// Keep the latest response: the readback only takes one at a time, so older ones would be dropped anyway.
				Renderer::Requests::FResponseHandle Latest;
				while (Renderer::Requests::FResponseHandle Response = Request->DequeueResponse())
				{
					Latest = MoveTemp(Response);
				}

				ENQUEUE_RENDER_COMMAND(UpdateSampledTexturesReadback)(
					[Readback = Readback, Response = MoveTemp(Latest)](FRHICommandListImmediate& RHICmdList) mutable
					{
						Readback->Update(RHICmdList, MoveTemp(Response));
					});

				ViewFamily.RenderRequests.Add(Request);
			}

			virtual void Draw(UCanvas* Canvas, APlayerController* PlayerController) override
			{
				if (!Canvas)
				{
					return;
				}

				// The endpoint picks the view's center by default. SizeX/SizeY are in pixels, but draw positions get scaled by the DPI scale.
				const float DPIScale = Canvas->GetDPIScale();
				const float CenterX = Canvas->SizeX * 0.5f / DPIScale;
				const float CenterY = Canvas->SizeY * 0.5f / DPIScale;
				const float ReticleHalfSize = 8.0f;
				{
					FCanvasLineItem HorizontalLine(FVector2D(CenterX - ReticleHalfSize, CenterY), FVector2D(CenterX + ReticleHalfSize, CenterY));
					HorizontalLine.SetColor(FLinearColor::Yellow);
					Canvas->DrawItem(HorizontalLine);

					FCanvasLineItem VerticalLine(FVector2D(CenterX, CenterY - ReticleHalfSize), FVector2D(CenterX, CenterY + ReticleHalfSize));
					VerticalLine.SetColor(FLinearColor::Yellow);
					Canvas->DrawItem(VerticalLine);
				}

				UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
				if (!Font)
				{
					return;
				}

				struct FLine
				{
					FString Text;
					FLinearColor Color;
				};
				TArray<FLine, TInlineAllocator<32>> Lines;
				Lines.Add({ TEXT("Sampled Textures"), FLinearColor(1.0f, 0.85f, 0.2f) });

				const FPickResult Result = Readback->GetResult();
				const bool bIsFresh = Result.Time >= 0.0 && FPlatformTime::Seconds() - Result.Time < 2.0;
				if (!bIsFresh || Result.MaterialName.IsNone())
				{
					Lines.Add({ TEXT("  (aim at a non-Nanite opaque mesh)"), FLinearColor::Gray });
				}
				else
				{
					Lines.Add({ FString::Printf(TEXT("Material: %s"), *Result.MaterialName.ToString()), FLinearColor(0.6f, 0.9f, 1.0f) });
					if (Result.Textures.IsEmpty())
					{
						Lines.Add({ TEXT("  (no textures sampled at this pixel)"), FLinearColor::Gray });
					}

					for (const TWeakObjectPtr<UTexture>& WeakTexture : Result.Textures)
					{
						const UTexture* Texture = WeakTexture.Get();
						if (!Texture)
						{
							continue;
						}

						int32 SizeX = 0;
						int32 SizeY = 0;
						if (const FTextureResource* Resource = Texture->GetResource())
						{
							SizeX = Resource->GetSizeX();
							SizeY = Resource->GetSizeY();
						}

						int32 NumMips = 0;
						int32 NumResidentMips = 0;
						if (Texture->IsStreamable())
						{
							const FStreamableRenderResourceState State = Texture->GetStreamableResourceState();
							NumMips = State.MaxNumLODs;
							NumResidentMips = State.NumResidentLODs;
						}

						Lines.Add({
							FString::Printf(TEXT("%s  %dx%d  mips %d/%d%s"), *Texture->GetName(), SizeX, SizeY, NumResidentMips, NumMips,
								Texture->VirtualTextureStreaming ? TEXT("  [VT]") : TEXT("")),
							FLinearColor::White });
					}
				}

				const float PositionX = 24.0f;
				const float PositionY = 96.0f;
				const float LineHeight = 16.0f;

				// A dark panel keeps the text readable over bright scenes. Text is drawn with the font measured at the DPI scale,
				// which TextSize doesn't account for; StrLen does, in pixels.
				float MaxTextWidth = 0.0f;
				for (const FLine& Line : Lines)
				{
					float TextWidth = 0.0f;
					float TextHeight = 0.0f;
					Canvas->StrLen(Font, Line.Text, TextWidth, TextHeight, /*bDPIAware*/ true);
					MaxTextWidth = FMath::Max(MaxTextWidth, TextWidth / DPIScale);
				}

				const float Padding = 6.0f;
				FCanvasTileItem Panel(
					FVector2D(PositionX - Padding, PositionY - Padding),
					FVector2D(MaxTextWidth + 2.0f * Padding, Lines.Num() * LineHeight + 2.0f * Padding),
					FLinearColor(0.0f, 0.0f, 0.0f, 0.7f));
				Panel.BlendMode = SE_BLEND_Translucent;
				Canvas->DrawItem(Panel);

				float DrawY = PositionY;
				for (const FLine& Line : Lines)
				{
					Canvas->SetDrawColor(Line.Color.ToFColor(true));
					Canvas->DrawText(Font, Line.Text, PositionX, DrawY);
					DrawY += LineHeight;
				}
			}

		private:
			TSharedRef<Renderer::Requests::FRequest> Request = MakeShared<Renderer::Requests::FRequest>();
			TSharedRef<FReadback, ESPMode::ThreadSafe> Readback = MakeShared<FReadback, ESPMode::ThreadSafe>();
		};

		FDelayedAutoRegisterHelper GRegisterDrawer(EDelayedRegisterRunPhase::EndOfEngineInit, []
		{
			UDebugDrawService::RegisterDrawer<FDrawer>(TEXT("SampledTextures"));
		});
	}
}

#endif // WITH_DEBUG_VIEW_MODES
