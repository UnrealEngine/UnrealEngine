// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeStringPrivate.h"

#include "MuT/NodeStringParameter.h"
#include "MuT/NodeImage.h"
#include "MuT/NodeRange.h"


namespace mu
{

	class NodeStringParameter::Private : public NodeString::Private
	{
	public:

		static FNodeType s_type;

		FString DefaultValue;
		FString Name;
		FString UID;

        TArray<Ptr<NodeImage>> m_additionalImages;

		TArray<Ptr<NodeRange>> Ranges;

	};

}
