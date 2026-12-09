// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanSkeletalMeshEditInteractiveTool.h"

// InteractiveToolsFramework
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"

// CharacterEditTools
#include "Tools/CharacterEditToolRegistry.h"

// MetaHumanTechEditTools
#include "MetaHumanSkeletalMeshEditTool.h"

// MetaHumanTechEditInteractiveTools
#include "Tools/MetaHumanSkeletalMeshEditManipulatorMechanic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanSkeletalMeshEditInteractiveTool)

namespace
{
	FString MakeSettingsCacheKey(EMetaHumanSkeletalMeshEditManipulatorMode InManipulatorMode)
	{
		// Suffix the key with the manipulator mode so Sculpt and Move persist their properties separately.
		return FString::Printf(TEXT("MetaHumanSkeletalMeshEditInteractiveTool_%s"),
			*StaticEnum<EMetaHumanSkeletalMeshEditManipulatorMode>()->GetAuthoredNameStringByValue(static_cast<int64>(InManipulatorMode)));
	}
}

bool UMetaHumanSkeletalMeshEditInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	// The tool is buildable only once the host has published the edit model to the registry.
	if (const UCharacterEditToolRegistry* Registry =
			SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Contains(ToolName);
	}
	return false;
}

UInteractiveTool* UMetaHumanSkeletalMeshEditInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMetaHumanSkeletalMeshEditInteractiveTool* Tool = NewObject<UMetaHumanSkeletalMeshEditInteractiveTool>(SceneState.ToolManager);
	Tool->ManipulatorMode = ManipulatorMode;
	Tool->ToolName = ToolName;
	return Tool;
}

UMetaHumanSkeletalMeshEditTool* UMetaHumanSkeletalMeshEditInteractiveTool::GetEditTool() const
{
	// Defined out of line so the header only needs a forward declaration of the model type.
	return EditTool.Get();
}

void UMetaHumanSkeletalMeshEditInteractiveTool::Setup()
{
	Super::Setup();

	if (const UCharacterEditToolRegistry* Registry =
			GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		EditTool = Registry->Find<UMetaHumanSkeletalMeshEditTool>(ToolName);
	}

	// Host the manipulator mechanic: it renders the handles for the active mode and forwards drags into the model.
	// The mechanic resolves the model itself (via GetParentTool()->GetEditTool()) rather than being handed a
	// pointer, so EditTool above lives in exactly one place.
	ManipulatorMechanic = NewObject<UMetaHumanSkeletalMeshEditManipulatorMechanic>(this);
	ManipulatorMechanic->Setup(this);
	ManipulatorMechanic->SetManipulatorMode(ManipulatorMode);

	// Add the property set as a tool property source (ITF renders it in the tool's details panel), restore the
	// user's persisted values, push them into the mechanic, then keep them in sync.
	Properties = NewObject<UMetaHumanSkeletalMeshEditInteractiveToolProperties>(this);
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this, MakeSettingsCacheKey(ManipulatorMode));

	// Set after the restore so it always matches this tool's mode, not a cached value.
	Properties->bSupportsAddPreview = ManipulatorMode == EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt;

	ApplyManipulatorProperties();

	Properties->WatchProperty(Properties->Size,
		[this](float InSize)
		{
			if (IsValid(ManipulatorMechanic))
			{
				ManipulatorMechanic->SetSizeMultiplier(InSize);
			}
		});
	Properties->WatchProperty(Properties->Speed,
		[this](float InSpeed)
		{
			if (IsValid(ManipulatorMechanic))
			{
				ManipulatorMechanic->SetSpeed(InSpeed);
			}
		});
	Properties->WatchProperty(Properties->bHideWhileDragging,
		[this](bool bInHide)
		{
			if (IsValid(ManipulatorMechanic))
			{
				ManipulatorMechanic->SetHideWhileDragging(bInHide);
			}
		});
	Properties->WatchProperty(Properties->AddPreviewLineLength,
		[this](float InLength)
		{
			if (IsValid(ManipulatorMechanic))
			{
				ManipulatorMechanic->SetAddPreviewLineLength(InLength);
			}
		});
	Properties->WatchProperty(Properties->bSymmetricModeling,
		[this](bool bInSymmetric)
		{
			// Symmetry lives on the mechanic rather than the model: the model takes it as a per-call argument to
			// each edit op, so there is no model-side symmetry state to set here.
			if (IsValid(ManipulatorMechanic))
			{
				ManipulatorMechanic->SetSymmetric(bInSymmetric);
			}
		});
}

void UMetaHumanSkeletalMeshEditInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (IsValid(Properties))
	{
		Properties->SaveProperties(this, MakeSettingsCacheKey(ManipulatorMode));
	}

	if (IsValid(ManipulatorMechanic))
	{
		ManipulatorMechanic->Shutdown();
		ManipulatorMechanic = nullptr;
	}

	Super::Shutdown(ShutdownType);
}

void UMetaHumanSkeletalMeshEditInteractiveTool::ApplyManipulatorProperties()
{
	if (!IsValid(Properties) || !IsValid(ManipulatorMechanic))
	{
		return;
	}

	ManipulatorMechanic->SetSizeMultiplier(Properties->Size);
	ManipulatorMechanic->SetSpeed(Properties->Speed);
	ManipulatorMechanic->SetHideWhileDragging(Properties->bHideWhileDragging);
	ManipulatorMechanic->SetSymmetric(Properties->bSymmetricModeling);
	ManipulatorMechanic->SetAddPreviewLineLength(Properties->AddPreviewLineLength);
}

void UMetaHumanSkeletalMeshEditInteractiveTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	// Drive the mechanic once per frame so it applies the drag delta accumulated from this frame's OS mouse
	// events as a single edit (the mechanic's own Tick is not called by the framework — the host tool forwards it).
	if (IsValid(ManipulatorMechanic))
	{
		ManipulatorMechanic->Tick(DeltaTime);
	}
}

void UMetaHumanSkeletalMeshEditInteractiveTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	// Forwarded for the same reason as Tick: the framework does not call a mechanic's Render, the host tool does.
	if (IsValid(ManipulatorMechanic))
	{
		ManipulatorMechanic->Render(RenderAPI);
	}
}