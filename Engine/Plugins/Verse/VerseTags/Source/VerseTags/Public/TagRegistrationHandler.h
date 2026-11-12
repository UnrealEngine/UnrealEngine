// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "GameFeatureStateChangeObserver.h"
#include "VerseTagTypeInfo.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UObject/Object.h"
#include "Tickable.h"

#include "TagRegistrationHandler.generated.h"

#define UE_API VERSETAGS_API

class UGameFeatureData;
namespace UE::Core
{
	struct FVersePath;
}
namespace verse
{ 
	class tag;
};
struct FGameFeatureDeactivatingContext;
struct FSolBuildResults;

#if WITH_EDITOR
class ISolarisRuntime;
#endif // #if WITH_EDITOR

/** Simple tree node for verse tags, this stores metadata about tags and their relationships with parent/children */
struct FVerseTagNode
{
	FVerseTagNode() {};
	UE_API FVerseTagNode(const FVerseTagTypeInfo& InTag, TSharedPtr<FVerseTagNode> InParentNode);

	/** Get the complete tag for the node, including all parent tags, delimited by periods */
	UE_API FName GetCompleteTagName() const;
	UE_API FString GetCompleteTagString() const;

	/** Get the simple tag for the node (doesn't include any parent tags) e.g. "A.B.C" would return "C" for the leaf node */
	UE_API FName GetSimpleTagName() const;

#if WITH_EDITORONLY_DATA
	/** Get the tag class display name represented by the node */
	UE_API FText GetTagDisplayName() const;
#endif

	/** Get the tag class Verse path represented by the node */
	UE_API UE::Core::FVersePath GetTagVersePath() const;

	/** Get the tag that this node represents */
	UE_API const FVerseTagTypeInfo& GetCompleteTag() const;

	/** Get the child nodes of this node */
	TArray< TSharedRef<FVerseTagNode> >& GetChildTagNodes() { return ChildTags; }
	const TArray< TSharedRef<FVerseTagNode> >& GetChildTagNodes() const { return ChildTags; }

	/** Add a child node to this node */
	UE_API void AddChildTagNode(const TSharedRef<FVerseTagNode>& InChildNode);

	/** Get the parent tag node of this node */
	TSharedPtr<FVerseTagNode> GetParentTagNode() const { return ParentNode; }
	UE_API void SetParentTagNode(const TSharedPtr<FVerseTagNode>& InParentNode);

private:

	/** Underlying tag for this node in the tree */
	FVerseTagTypeInfo Tag;

	/** Child tag nodes */
	TArray<TSharedRef<FVerseTagNode> > ChildTags;

	/** Owner tag node, if any */
	TSharedPtr<FVerseTagNode> ParentNode;
};

/** Delegate called when root tags have been populated */

/**
 * Class to be created by the module which owns the verse tag class. Should occur prior to the construction of any 
 * tag based objects/assets. 
 */
UCLASS(MinimalAPI)
class UTagRegistrationHandler : public UObject, public IGameFeatureStateChangeObserver, public FTickableGameObject
{
	GENERATED_BODY()

public:
	
	UE_API ~UTagRegistrationHandler();

	UE_API void Initialize();

	UE_API void Shutdown();

	UE_API void GatherAndRegisterTags();

	// Queries
	const TArray<TSharedRef<FVerseTagNode>>& GetRootTags() {return RootTags;}

	// FTickableGameObject
	UE_API virtual void Tick(float DeltaTime) override;
	UE_API virtual bool IsTickable() const override;
	virtual ETickableTickType GetTickableTickType() const override { return (HasAnyFlags(RF_ClassDefaultObject) ? ETickableTickType::Never : ETickableTickType::Conditional); }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UTagRegistrationHandler, STATGROUP_Tickables); }
	virtual bool IsTickableInEditor() const override { return true; }
	// ~FTickableGameObject

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRootTagsGathered, const TArray<TSharedRef<FVerseTagNode>>& /*RootTags*/);
	FOnRootTagsGathered OnRootTagsGathered;

private: 

	UE_API void RegisterWithGameFeaturesSubsystem();
	UE_API virtual void OnGameFeatureActivating(const UGameFeatureData* GameFeatureData, const FString& PluginURL) override;
	UE_API virtual void OnGameFeatureDeactivating(const UGameFeatureData* GameFeatureData, FGameFeatureDeactivatingContext& Context, const FString& PluginURL) override;

	bool bInitialized = false;

	bool bGatherAndRegisterTagsNextFrame = false;

	/* Array of all root tags (no parent) and links to all children */
	TArray< TSharedRef<FVerseTagNode> > RootTags;

#if WITH_EDITOR
	UE_API void OnScriptCompileStarted(const TSharedRef<FSolBuildResults>& /*BuildResults*/);

	UE_API void OnScriptCompileCompleted(const TSharedRef<FSolBuildResults>& /*BuildResults*/);

	FDelegateHandle OnScriptBuildStartedHandle;

	FDelegateHandle OnScriptBuildCompleteHandle;

	bool bFirstTimeCompileCompleted = false;
#endif // #if WITH_EDITOR
};

#undef UE_API
