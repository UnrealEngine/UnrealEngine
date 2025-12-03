// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "StateCentricView/View/SStateTreeExtendableNode.h"
#include "StateTreeState.h"

struct FSlateBrush;

class IStructureDetailsView;
class FStateTreeViewModel;
class SButton;
class UStateTreeState;

namespace UE::StateTree::Editor::StateCentricView
{


/**
 * Experimental. Node used to show a single state's parent selection behavior
 */
class SParentSelectionNode : public SStateTreeExtendableNode
{

public:

	static const FName NodeID;

public:

	//~ Begin SExtendableNode Interface
	virtual FName GetNodeName() const override;
	//~ End SExtendableNode Interface

protected:

	//~ Begin SExtendableNode Interface
	virtual void Construct_GenerateBuiltInExtensions(const EExtendableNodeLOD InLOD) override;
	virtual TSharedRef<SWidget> Construct_GenerateNodeHeader(const EExtendableNodeLOD InLOD) override;
	virtual TSharedRef<SWidget> Construct_GenerateNodeBody(const EExtendableNodeLOD InLOD) override;
	//~ End SExtendableNode Interface

private:

	TSharedPtr<FDeferredCleanupSlateBrush> ParentStateBrush;
};


} // namespace UE::StateTree::Editor::StateCentricView