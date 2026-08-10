// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/NotCVRefTo.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Primitives/DoodlePrimitive.h"
#include "Templates/Decay.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include <type_traits>

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FDoodleScene;

/** Describes what this tool is being used for */
struct FSlateToolContext
{
	/** Reference to scene that the tool should mutate */
	FDoodleScene& SceneRef;

	/** If set, point that the tool should act on */
	TOptional<FVector2f> Point;
};

/** Settings when using the tool */
struct FSlateToolSettings
{
	/** Core data for a primitive (e.g. layer) */
	FPrimitiveDesc Desc;

	/** Brush properties to use (size, color, etc.) */
	FBrushStyle BrushStyle;
};

/** The requirements a type must meet to be used as a slate tool */
template<typename T>
concept CSlateTool = std::is_move_constructible_v<T> && requires(T& InTool, const FSlateToolContext& InContext, const FSlateToolSettings& InSettings)
{
	InTool.OnStart(InContext, InSettings);
	InTool.OnUpdate(InContext);
	InTool.OnCommit(InContext);
	InTool.OnEnd();
};

/**
 * Wrapper that holds any CSlateTool.
 * A default constructed instance holds no tool, which can be understood as "no tool present or active".
 */
struct FSlateTool
{
	FSlateTool() = default;
	~FSlateTool() = default;

	template<typename InToolType>
		requires CSlateTool<typename TDecay<InToolType>::Type> && UE::CNotCVRefTo<InToolType, FSlateTool>
	FSlateTool(InToolType&& InTool)
		: Impl(MakeUnique<TSlateToolImpl<typename TDecay<InToolType>::Type>>(Forward<InToolType>(InTool)))
	{
	}

	FSlateTool(const FSlateTool& InOther) = delete;

	/** Moves clear the source's active flag so that bActive never outlives its implementation */
	FSlateTool(FSlateTool&& InOther)
		: Impl(MoveTemp(InOther.Impl))
		, bActive(InOther.bActive)
	{
		InOther.bActive = false;
	}

	FSlateTool& operator=(const FSlateTool& InOther) = delete;
	FSlateTool& operator=(FSlateTool&& InOther)
	{
		if (this != &InOther)
		{
			Impl = MoveTemp(InOther.Impl);
			bActive = InOther.bActive;
			InOther.bActive = false;
		}
		return *this;
	}

	/** Determines if this slate tool was constructed with a valid tool */
	UE_API bool IsValid() const;

	/** Determines whether the tool is currently active */
	UE_API bool IsActive() const;

	/**
	 * Called to start the tool. Sets the tool to 'active'. Does nothing if no tool is held or it is already active.
	 * @param InContext context for what the tool is being used for (e.g. which scene to mutate)
	 * @param InToolSettings settings for the tool (layer, brush size, etc.)
	 */
	UE_API void Start(const FSlateToolContext& InContext, const FSlateToolSettings& InToolSettings);

	/** Called to update the tool with the latest context information. Does nothing if the tool is not active. */
	UE_API void Update(const FSlateToolContext& InContext);

	/** Called as the final change for the tool before calling end. Does nothing if the tool is not active. */
	UE_API void Commit(const FSlateToolContext& InContext);

	/** Called to deactivate the tool. Does nothing if the tool is not active. */
	UE_API void End();

private:
	struct ISlateToolImpl
	{
		virtual ~ISlateToolImpl() = default;
		virtual void Start(const FSlateToolContext& InContext, const FSlateToolSettings& InToolSettings) = 0;
		virtual void Update(const FSlateToolContext& InContext) = 0;
		virtual void Commit(const FSlateToolContext& InContext) = 0;
		virtual void End() = 0;
	};

	template<CSlateTool T>
	struct TSlateToolImpl final : public ISlateToolImpl
	{
		explicit TSlateToolImpl(T InTool)
			: Tool(MoveTemp(InTool))
		{
		}
		//~ Begin ISlateToolImpl
		virtual void Start(const FSlateToolContext& InContext, const FSlateToolSettings& InSettings) override
		{
			Tool.OnStart(InContext, InSettings);
		}
		virtual void Update(const FSlateToolContext& InContext) override
		{
			Tool.OnUpdate(InContext);
		}
		virtual void Commit(const FSlateToolContext& InContext) override
		{
			Tool.OnCommit(InContext);
		}
		virtual void End() override
		{
			Tool.OnEnd();
		}
		//~ End ISlateToolImpl
		T Tool;
	};

	TUniquePtr<ISlateToolImpl> Impl;
	bool bActive = false;
};

} // UE::Doodle

#undef UE_API
