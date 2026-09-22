// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimMixerNodes/MovieSceneMixerInjectionSiteNode.h"
#include "AnimMixerDescReconcile.h"

#include "AnimMixerOps/MovieSceneAnimMixerBlendOps.h"
#include "MovieSceneAnimMixerModule.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneMixerInjectionSiteNode)

void FMovieSceneMixerInjectionComponent::SetMixerTree(
	const FAnimNextVariableReference& Site,
	const UE::MovieScene::FAnimMixerNodeDescPtr& NodeDesc)
{
	if (NodeDesc.IsValid())
	{
		PendingBySite.Add(Site.GetName(), NodeDesc);
	}
	else
	{
		PendingBySite.Remove(Site.GetName());
	}
}

void FMovieSceneMixerInjectionComponent::ReportLiveSite(FName Site)
{
	if (LiveSites.IsEmpty())
	{
		DefaultSite = Site;
	}
	LiveSites.Add(Site);
}

UE::MovieScene::FAnimMixerNodeDescPtr FMovieSceneMixerInjectionComponent::FindMixerTree(FName Site) const
{
	// A site left unnamed would otherwise find the unnamed publication directly, so the default site
	// gate below has to apply to it as well.
	const UE::MovieScene::FAnimMixerNodeDescPtr* Found = Site.IsNone() ? nullptr : PendingBySite.Find(Site);
	if (!Found && Site == DefaultSite)
	{
		// A target that names no site publishes under no name, meaning whichever site the module
		// authored. Without this, a sequence left at its defaults has nowhere its tree can land.
		Found = PendingBySite.Find(NAME_None);
	}
	return Found ? *Found : UE::MovieScene::FAnimMixerNodeDescPtr();
}

UE::UAF::FUAFAnimNodePtr FMovieSceneMixerInjectionSiteNodeDesc::CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const
{
	return UE::UAF::MakeAnimNode<UE::MovieScene::FMovieSceneMixerInjectionSiteNode>(Context, *this);
}

namespace UE::MovieScene
{

FMovieSceneMixerInjectionSiteNode::FMovieSceneMixerInjectionSiteNode(
	UE::UAF::FUAFAnimGraphUpdateContext& Context,
	const FMovieSceneMixerInjectionSiteNodeDesc& InDesc)
	: UE::UAF::FUAFModifierAnimNode(Context)
	, Desc(InDesc)
	, Site(InDesc.Site)
{
	InitializeAs<FMovieSceneMixerInjectionSiteNode>(Context);
	InitializeModifier(Context, InDesc);

	// The authored pose, kept aside so a mixer can be layered over it and removed again later.
	SourcePose = GetChild();
}

void FMovieSceneMixerInjectionSiteNode::AdoptMixerTree(
	UE::UAF::FUAFAnimGraphUpdateContext& Context,
	const FAnimMixerNodeDescPtr& NodeDesc)
{
	using namespace UE::UAF;

	// A node may only be given a parent while it has none, so the authored pose has to be detached
	// from wherever it currently hangs before it can be moved. That is either this site directly, or
	// the base pose of the tree hosted last time.
	if (GraftedInto)
	{
		GraftedInto->SetGraftedPose(Context, nullptr);
		GraftedInto = nullptr;
	}
	SetChild(Context, nullptr);

	if (!NodeDesc.IsValid() || !NodeDesc->IsValid())
	{
		// Nothing published, so the site goes back to passing its own pose straight through.
		SetChild(Context, SourcePose);
		HostedTree.Reset();
		return;
	}

	FUAFAnimNodePtr MixerRoot = NodeDesc->Get<FUAFAnimNodeDesc>().CreateInstance(Context);
	if (!MixerRoot.IsValid())
	{
		// Record the tree even though it was rejected, so the next update sees no change and does not
		// rebuild it again for as long as the same one stays published.
		SetChild(Context, SourcePose);
		HostedTree = NodeDesc;
		return;
	}

	// Put the animation that was already playing here underneath the mixer, so the mixer layers over
	// it instead of replacing it. The base pose sits at the bottom of the mixer's tree with every
	// blend and decoration wrapped around it, so this searches rather than inspecting the root.
	FMovieSceneMixerBasePoseNode* BasePose = MixerRoot->FindInterface<FMovieSceneMixerBasePoseNode>();
	if (!BasePose)
	{
		// Keep passing the authored pose through. Hosting a tree with nowhere to graft it would
		// replace the host's animation rather than layer over it, and leave this node parentless.
		UE_LOGF(LogMovieSceneAnimMixer, Warning,
			"Sequencer mixer site %ls was published a tree with no base pose, so it cannot layer over "
			"the animation already playing here. The tree is ignored.",
			*Site.ToString());

		// Recorded as above, so this reports once rather than every update.
		SetChild(Context, SourcePose);
		HostedTree = NodeDesc;
		return;
	}

	BasePose->SetGraftedPose(Context, SourcePose);
	GraftedInto = BasePose;

	SetChild(Context, MixerRoot);
	HostedTree = NodeDesc;
}

void FMovieSceneMixerInjectionSiteNode::PreUpdate(UE::UAF::FUAFAnimGraphUpdateContext& Context)
{
	using namespace UE::UAF;

	FUAFModifierAnimNode::PreUpdate(Context);

	// A site in a UAF module reads what the mixer published to the module's component. One in a tree
	// running on its own has no component, and reads what was published on its description.
	FMovieSceneMixerInjectionComponent* Injection = GetCachedComponent<FMovieSceneMixerInjectionComponent>();
	if (Injection)
	{
		// Saying so here rather than from the asset is what lets a site behind a branch still count,
		// and it is how the target system knows this actor takes a tree rather than a program. It
		// comes before the lookup so that the first site to report is the one an unnamed publication
		// lands on from its first update.
		Injection->ReportLiveSite(Site);
	}

	const FAnimMixerNodeDescPtr Published = Injection ? Injection->FindMixerTree(Site) : Desc.PublishedTree;

	// Rebuilding would discard whatever the hosted nodes have accumulated, so only do it when the
	// mixer publishes a tree of a different shape.
	if (Published != HostedTree)
	{
		AdoptMixerTree(Context, Published);
	}
}

#if UAF_TRACE_ENABLED
FString FMovieSceneMixerInjectionSiteNode::GetDebugName() const
{
	return FString::Printf(TEXT("Sequencer Mixer Site (%s)"), *Site.ToString());
}

UStruct* FMovieSceneMixerInjectionSiteNode::GetDebugStruct() const
{
	return FMovieSceneMixerInjectionSiteNodeDesc::StaticStruct();
}
#endif

} // namespace UE::MovieScene

UE_MOVIESCENE_REGISTER_MIXER_DESC(FMovieSceneMixerInjectionSiteNodeDesc)
