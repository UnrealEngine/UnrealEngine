// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionGraphData.h"

#if WITH_EDITOR
#include "EdGraph/EdGraphNode.h"
#include "Editor/IEditorMaterialGraphProvider.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialExpressionComment)

#if WITH_EDITOR

void UMaterialExpressionComment::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	IEditorMaterialGraphProvider* MaterialGraphProvider = GEditorMaterialGraphProvider;

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Text))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			GraphNode->NodeComment = Text;
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CommentColor))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeColor(GraphNode, CommentColor);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, FontSize))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeFontSize(GraphNode, FontSize);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bColorCommentBubble))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeColorBubble(GraphNode, bColorCommentBubble);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bCommentBubbleVisible_InDetailsPanel))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeBubbleVisible(GraphNode, bCommentBubbleVisible_InDetailsPanel);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bGroupMode))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeGroupMode(GraphNode, bGroupMode);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bLocked))
	{
		if (UEdGraphNode* GraphNode = GetPartial<FMaterialExpressionGraphData>().GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeLocked(GraphNode, bLocked);
		}
	}

	// Don't need to update preview after changing comments
	bNeedToUpdatePreview = false;
}

bool UMaterialExpressionComment::Modify( bool bAlwaysMarkDirty/*=true*/ )
{
	bool bResult = Super::Modify(bAlwaysMarkDirty);

	// Don't need to update preview after changing comments
	bNeedToUpdatePreview = false;

	return bResult;
}

void UMaterialExpressionComment::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(TEXT("Comment"));
}

bool UMaterialExpressionComment::MatchesSearchQuery( const TCHAR* SearchQuery )
{
	if( Text.Contains(SearchQuery) )
	{
		return true;
	}

	return Super::MatchesSearchQuery(SearchQuery);
}
#endif // WITH_EDITOR
