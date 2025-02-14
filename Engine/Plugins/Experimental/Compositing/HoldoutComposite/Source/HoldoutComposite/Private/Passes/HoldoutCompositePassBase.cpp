// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/HoldoutCompositePassBase.h"

#include "HoldoutComposite.h"
#include "Passes/HoldoutCompositePassMerge.h"

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			FRenderWork::FRenderWork()
				: InputProcessing{}
				, FramePasses{}
				, FrameAllocator(new FSceneRenderingBulkObjectAllocator{})
			{ }

			const FRenderWork& FRenderWork::GetDefault()
			{
				static FRenderWork DefaultRenderWork = []() -> FRenderWork
					{
						FRenderWork RenderWork;

						constexpr EHoldoutCompositePassInput Input0 = EHoldoutCompositePassInput::Default;
						constexpr EHoldoutCompositePassInput Input1 = EHoldoutCompositePassInput::CompositeRenderPass;

						TArray<const IHoldoutCompositePassProxy*>& SSRInputWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::SSRInput);
						TArray<const IHoldoutCompositePassProxy*>& AfterTonemapWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::Tonemap);

						SSRInputWork.Add(RenderWork.FrameAllocator->Create<FHoldoutCompositePassMergeProxy>(Input0, Input1));
						AfterTonemapWork.Add(RenderWork.FrameAllocator->Create<FHoldoutCompositePassMergeProxy>(Input0, Input1));

						return RenderWork;
					}();

				return DefaultRenderWork;
			}

			void FRenderWork::AddCompositeProcessing(EHoldoutCompositePassInput InputType, TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses)
			{
				TPair<EHoldoutCompositePassInput, TArray<const IHoldoutCompositePassProxy*>> Pair = { InputType, TArray<const IHoldoutCompositePassProxy*>{} };

				RegisterPasses(InPasses, Pair.Value);

				InputProcessing.Add(MoveTemp(Pair));
			}

			void FRenderWork::AddPostProcessing(ISceneViewExtension::EPostProcessingPass InLocation, TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses)
			{
				if (InPasses.IsEmpty())
				{
					return;
				}

				TArray<const IHoldoutCompositePassProxy*>& Proxies = FramePasses.Add(InLocation);
				RegisterPasses(InPasses, Proxies);
			}

			void FRenderWork::RegisterPasses(TArrayView<TObjectPtr<UHoldoutCompositePassBase>> InPasses, TArray<const IHoldoutCompositePassProxy*>& OutProxies)
			{
				for (const TObjectPtr<UHoldoutCompositePassBase>& Pass : InPasses)
				{
					if (IsValid(Pass))
					{
						if (!Pass->bIsEnabled)
						{
							continue;
						}

						IHoldoutCompositePassProxy* OutProxy;
						if (Pass->GetProxy(*FrameAllocator, OutProxy))
						{
							OutProxies.Add(OutProxy);
						}
					}
				}
			}
		}
	}
}

UHoldoutCompositePassBase::UHoldoutCompositePassBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, OwnerPrivate(GetTypedOuter<AHoldoutComposite>())
{

}

UHoldoutCompositePassBase::~UHoldoutCompositePassBase() = default;

#if WITH_EDITOR
bool UHoldoutCompositePassBase::CanEditChange(const FProperty* InProperty) const
{
	if (InProperty)
	{
		// We don't support changing this property as it is fully controlled by Niagara in both batached and solo mode
		if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UHoldoutCompositePassBase, Input0))
		{
			return bCanEditInput;
		}
	}

	return Super::CanEditChange(InProperty);
}

void UHoldoutCompositePassBase::SetCanEditInput(bool bInEdit)
{
	bCanEditInput = bInEdit;
}

TArray<FString> UHoldoutCompositePassBase::GetRestrictedInputs() const
{
	if (IsValid(OwnerPrivate))
	{
		const UTexture* Texture = OwnerPrivate->GetCompositeTexture();
		if (Texture != nullptr)
		{
			return {};
		}
	}

	return { TEXT("CompositeTexture") };
}
#endif

