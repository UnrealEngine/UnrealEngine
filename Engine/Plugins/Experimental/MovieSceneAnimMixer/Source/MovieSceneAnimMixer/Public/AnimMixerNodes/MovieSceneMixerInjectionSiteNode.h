// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimMixerComponentTypes.h"
#include "CoreTypes.h"
#include "Module/UAFModuleInstanceComponent.h"
#include "Variables/AnimNextVariableReference.h"
#include "UAF/AnimNodeCore/IUAFNodeComponentCache.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"

#include "MovieSceneMixerInjectionSiteNode.generated.h"

/**
 * Holds the mixer trees Sequencer wants evaluated inside a running graph.
 *
 * Sequencer cannot build anim nodes, because constructing one needs an update context that only
 * exists while the graph is updating. So it publishes descriptions here and the site builds them.
 */
USTRUCT()
struct FMovieSceneMixerInjectionComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()

	/**
	 * Latest tree per site, replaced whenever the mixer rebuilds its shape.
	 *
	 * Keyed by name so the two ends can name a site however suits them. A track resolves its target
	 * through a variable reference, while a site in a graph is authored as a plain name.
	 */
	TMap<FName, UE::MovieScene::FAnimMixerNodeDescPtr> PendingBySite;

	/**
	 * The sites this graph contained during its last update, reported by the site nodes themselves.
	 *
	 * An actor authored for the old injection has none of these, and one authored for anim nodes has
	 * the site its graph declares. That is what tells the two kinds of actor apart, and it comes from
	 * the graph rather than from the asset because a site may sit behind a branch. Cleared each time
	 * a publication is taken, so a branch closing takes its site out again.
	 */
	TSet<FName> LiveSites;

	/**
	 * The site that takes a publication naming no site, which is the first one to report itself in an
	 * update.
	 *
	 * Handing an unnamed publication to every site would graft the same tree into the graph once per
	 * site, so exactly one of them receives it, and a track that means another has to name it.
	 */
	FName DefaultSite;

	/** Publishes the tree a site should evaluate. A null description clears the site. */
	MOVIESCENEANIMMIXER_API void SetMixerTree(
		const FAnimNextVariableReference& Site,
		const UE::MovieScene::FAnimMixerNodeDescPtr& NodeDesc);

	/**
	 * Returns the tree published for a site, or null when nothing is published.
	 *
	 * A site with nothing published under its own name receives the unnamed publication only if it is
	 * the default site, so the site has to have reported itself before asking.
	 */
	MOVIESCENEANIMMIXER_API UE::MovieScene::FAnimMixerNodeDescPtr FindMixerTree(FName Site) const;

	/** Called by a site node each update to say the graph has a site of this name. */
	MOVIESCENEANIMMIXER_API void ReportLiveSite(FName Site);
};

/**
 * A point in a graph where Sequencer may layer a mixer over the animation already playing.
 *
 * Passthrough until a mixer is published for its tag. The pose wired into Input is what the mixer
 * blends over, so gameplay animation keeps running underneath rather than being replaced.
 */
USTRUCT(DisplayName = "Sequencer Mixer Injection Site")
struct FMovieSceneMixerInjectionSiteNodeDesc : public UE::UAF::FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	/**
	 * Which mixer targets this site.
	 *
	 * A track that names no site reaches a site that names none either, which is what lets a default
	 * work without either end having to be configured. Only worth setting when a graph has more than
	 * one site and a track needs to say which of them it means.
	 */
	UPROPERTY(EditAnywhere, Category = Properties)
	FName Site;

	/**
	 * The tree to evaluate here when there is no module instance to publish through.
	 *
	 * A site inside a UAF module reads its tree from FMovieSceneMixerInjectionComponent, which is
	 * where the mixer publishes. A host that runs a tree on its own has no module and so no such
	 * component, and publishes here instead. Read every update, so it can change between frames.
	 */
	UE::MovieScene::FAnimMixerNodeDescPtr PublishedTree;

	//~ Begin FUAFAnimNodeDesc interface
	MOVIESCENEANIMMIXER_API virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override;
	//~ End FUAFAnimNodeDesc interface
};

namespace UE::MovieScene
{

struct FMovieSceneMixerBasePoseNode;

/** Builds and hosts the mixer tree published for its site. */
class FMovieSceneMixerInjectionSiteNode
	: public UE::UAF::FUAFModifierAnimNode
	, public UE::UAF::IUAFNodeComponentCaches<FMovieSceneMixerInjectionComponent>
{
public:

	typedef FMovieSceneMixerInjectionSiteNodeDesc DescType;

	MOVIESCENEANIMMIXER_API explicit FMovieSceneMixerInjectionSiteNode(
		UE::UAF::FUAFAnimGraphUpdateContext& Context,
		const FMovieSceneMixerInjectionSiteNodeDesc& InDesc);

#if UAF_TRACE_ENABLED
	MOVIESCENEANIMMIXER_API virtual FString GetDebugName() const override;
	MOVIESCENEANIMMIXER_API virtual UStruct* GetDebugStruct() const override;
#endif

protected:

	//~ Begin FUAFAnimNode interface
	MOVIESCENEANIMMIXER_API virtual void PreUpdate(UE::UAF::FUAFAnimGraphUpdateContext& Context) override;
	//~ End FUAFAnimNode interface

private:

	/** Rebuilds the hosted tree, grafting the displaced pose underneath it. */
	void AdoptMixerTree(UE::UAF::FUAFAnimGraphUpdateContext& Context, const FAnimMixerNodeDescPtr& NodeDesc);

	/** Re-read each update, so a tree published between frames is picked up. */
	const FMovieSceneMixerInjectionSiteNodeDesc& Desc;

	FName Site;

	/** The authored pose this site was wired to, kept so it can be restored and re-grafted. */
	UE::UAF::FUAFAnimNodePtr SourcePose;

	/** The tree currently hosted, so an unchanged publication does not rebuild and lose node state. */
	FAnimMixerNodeDescPtr HostedTree;

	/** Where SourcePose is grafted, so it can be detached before being moved. Null when unhosted. */
	FMovieSceneMixerBasePoseNode* GraftedInto = nullptr;
};

} // namespace UE::MovieScene
