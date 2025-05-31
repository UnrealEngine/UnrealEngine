// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/Nodes/MovieGraphWidgetRendererBaseNode.h"

#include "MovieGraphBurnInNode.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

// Forward Declares
class SVirtualWindow;
class UMovieGraphBurnInWidget;
class UMovieGraphDefaultRenderer;
struct FMovieGraphRenderPassLayerData;

/** A node which generates a widget burn-in, rendered to a standalone image or composited on top of a render layer. */
UCLASS(MinimalAPI)
class UMovieGraphBurnInNode : public UMovieGraphWidgetRendererBaseNode
{
	GENERATED_BODY()

public:
	UE_API UMovieGraphBurnInNode();

#if WITH_EDITOR
	UE_API virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
#endif

	/**
	 * Gets an existing widget instance of type WidgetClass if one has been created. Otherwise, returns a new instance
	 * of WidgetClass with owner InOwner.
	 */
	UE_API TObjectPtr<UMovieGraphBurnInWidget> GetOrCreateBurnInWidget(UClass* WidgetClass, UWorld* InOwner);

public:
	static UE_API const FString RendererName;

	/** The path to the default widget class that will be used for the burn-in. */
	static UE_API const FString DefaultBurnInWidgetAsset;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_BurnInClass : 1;

	/** The widget that the burn-in should use. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(MetaClass="/Script/MovieRenderPipelineCore.MovieGraphBurnInWidget", EditCondition="bOverride_BurnInClass"), Category="Widget Settings")
	FSoftClassPath BurnInClass;

protected:
	/** A burn-in pass for a specific render layer. Instances are stored on the UMovieGraphWidgetRendererBaseNode CDO. */
	struct FMovieGraphBurnInPass final : public FMovieGraphWidgetPass
	{
		virtual void Setup(TWeakObjectPtr<UMovieGraphDefaultRenderer> InRenderer, const FMovieGraphRenderPassLayerData& InLayer) override;
		virtual TSharedPtr<SWidget> GetWidget(UMovieGraphWidgetRendererBaseNode* InNodeThisFrame) override;
		virtual void Render(const FMovieGraphTraversalContext& InFrameTraversalContext, const FMovieGraphTimeStepData& InTimeData) override;
		virtual int32 GetCompositingSortOrder() const override;

		/** Gets the burn-in class that this pass will be using. */
		UClass* GetBurnInClass() const;

	private:
		TObjectPtr<UMovieGraphBurnInWidget> GetBurnInWidget(UMovieGraphWidgetRendererBaseNode* InNodeThisFrame) const;
		TSubclassOf<UMovieGraphBurnInWidget> CachedBurnInWidgetClass;
	};

private:
	/** Burn-in widget instances shared with all FMovieGraphBurnInPass instances, keyed by burn-in class. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UClass>, TObjectPtr<UMovieGraphBurnInWidget>> BurnInWidgetInstances;

protected:
	// UMovieGraphWidgetRendererBaseNode Interface
	UE_API virtual TUniquePtr<FMovieGraphWidgetPass> GeneratePass() override;
	// ~UMovieGraphWidgetRendererBaseNode Interface
	
	// UMovieGraphRenderPassNode Interface
	UE_API virtual void GatherOutputPassesImpl(UMovieGraphEvaluatedConfig* InConfig, TArray<FMovieGraphRenderDataIdentifier>& OutExpectedPasses) const override;
	virtual FString GetRendererNameImpl() const override { return RendererName; }
	UE_API virtual void TeardownImpl() override;
	// ~UMovieGraphRenderPassNode Interface
};

#undef UE_API
