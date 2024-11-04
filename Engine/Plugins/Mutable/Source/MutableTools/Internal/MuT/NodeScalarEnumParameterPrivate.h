// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeScalarPrivate.h"

#include "MuT/NodeScalarEnumParameter.h"
#include "MuT/NodeImage.h"
#include "MuR/ParametersPrivate.h"


namespace mu
{


	class NodeScalarEnumParameter::Private : public NodeScalar::Private
	{
	public:

		static FNodeType s_type;

		FString Name;
		FString UID;
		int32 DefaultValue = 0;

		struct FOption
		{
			FString name;
			float value;
		};

		TArray<FOption> Options;

		TArray<Ptr<NodeRange>> Ranges;
	};

}

