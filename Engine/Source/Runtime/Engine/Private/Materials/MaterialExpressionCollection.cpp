// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialExpressionCollection.h"

#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionComment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialExpressionCollection)

void FMaterialExpressionCollection::AddExpression(UMaterialExpression* InExpression)
{
	Expressions.AddUnique(InExpression);
}

void FMaterialExpressionCollection::RemoveExpression(UMaterialExpression* InExpression)
{
	Expressions.Remove(InExpression);
}

void FMaterialExpressionCollection::AddComment(UMaterialExpressionComment* InExpression)
{
	EditorComments.AddUnique(InExpression);
}

void FMaterialExpressionCollection::RemoveComment(UMaterialExpressionComment* InExpression)
{
	EditorComments.Remove(InExpression);
}

void FMaterialExpressionCollection::Empty()
{
	Expressions.Empty();
	EditorComments.Empty();
}
