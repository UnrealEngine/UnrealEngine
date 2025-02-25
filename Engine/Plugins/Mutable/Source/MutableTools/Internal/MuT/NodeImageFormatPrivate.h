// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeImageFormat.h"
#include "MuT/NodeImagePrivate.h"
#include "MuR/ImagePrivate.h"


namespace mu
{


	class NodeImageFormat::Private : public NodeImage::Private
	{
	public:

		static FNodeType s_type;

		EImageFormat m_format = EImageFormat::None;
		EImageFormat m_formatIfAlpha = EImageFormat::None;
        NodeImagePtr m_source;

	};


}
