// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundFrontendDocumentModifyDelegates.h"


namespace Metasound::Frontend
{
	FDocumentModifyDelegates::FDocumentModifyDelegates()
	{
		AddPageDelegates(Frontend::DefaultPageID);
	}

	FDocumentModifyDelegates::FDocumentModifyDelegates(const FMetasoundFrontendDocument& Document)
		: FDocumentModifyDelegates()
	{
		Document.RootGraph.IterateGraphPages([this](const FMetasoundFrontendGraph& Graph)
		{
			AddPageDelegates(Graph.PageID);
		});
	}

	void FDocumentModifyDelegates::AddPageDelegates(const FGuid& InPageID)
	{
		bool bDelegatesAdded = false;

		if (!PageNodeDelegates.Contains(InPageID))
		{
			bDelegatesAdded = true;
			PageNodeDelegates.Add(InPageID, FNodeModifyDelegates());
		}

		if (!PageEdgeDelegates.Contains(InPageID))
		{
			checkf(bDelegatesAdded, TEXT("All page delegates should be initialized together."));
			PageEdgeDelegates.Add(InPageID, FEdgeModifyDelegates());
		}
		else
		{
			checkf(!bDelegatesAdded, TEXT("Page delegates should be initialized together, but were not reflective of same initial state when attempting to add delegates."));
		}

		if (bDelegatesAdded)
		{
			PageDelegates.OnPageAdded.Broadcast(FDocumentMutatePageArgs{ InPageID });
		}
	}

	FNodeModifyDelegates& FDocumentModifyDelegates::FindNodeDelegatesChecked(const FGuid& InPageID)
	{
		return PageNodeDelegates.FindChecked(InPageID);
	}

	FEdgeModifyDelegates& FDocumentModifyDelegates::FindEdgeDelegatesChecked(const FGuid& InPageID)
	{
		return PageEdgeDelegates.FindChecked(InPageID);
	}

	void FDocumentModifyDelegates::IterateGraphEdgeDelegates(TFunctionRef<void(FEdgeModifyDelegates&)> Func)
	{
		for (TPair<FGuid, FEdgeModifyDelegates>& Delegates : PageEdgeDelegates)
		{
			Func(Delegates.Value);
		}
	}

	void FDocumentModifyDelegates::IterateGraphNodeDelegates(TFunctionRef<void(FNodeModifyDelegates&)> Func)
	{
		for (TPair<FGuid, FNodeModifyDelegates>& Delegates : PageNodeDelegates)
		{
			Func(Delegates.Value);
		}
	}

	void FDocumentModifyDelegates::RemovePageDelegates(const FGuid& InPageID, bool bBroadcastNotify)
	{
		checkf(InPageID != ::Metasound::Frontend::DefaultPageID, TEXT("Cannot remove delegates for the default page. Should always contain default page delegates."));

		if (bBroadcastNotify)
		{
			PageDelegates.OnRemovingPage.Broadcast(FDocumentMutatePageArgs { InPageID });
		}

		PageNodeDelegates.Remove(InPageID);
		PageEdgeDelegates.Remove(InPageID);
	}
} // namespace Metasound::Frontend
