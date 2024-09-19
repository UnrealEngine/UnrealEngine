// Copyright Epic Games, Inc. All Rights Reserved.

#include "Expressions/Arrays/TG_Expression_Array.h"

#include "TG_Graph.h"
#include "2D/TextureHelper.h"
#include "Model/StaticImageResource.h"

void UTG_Expression_Array4::Evaluate(FTG_EvaluationContext* InContext)
{
	Super::Evaluate(InContext);

	Output.SetNum(4);

	//Output[0] = Input1;
	//Output[1] = Input2;
	//Output[2] = Input3;
	//Output[3] = Input4;

	Output.Set(0, Input1);
	Output.Set(1, Input2);
	Output.Set(2, Input3);
	Output.Set(3, Input4);
}
