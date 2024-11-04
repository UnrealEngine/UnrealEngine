// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuT/NodeImageParameter.h"

#include "Misc/AssertionMacros.h"
#include "MuT/NodeImageParameterPrivate.h"
#include "MuT/NodePrivate.h"


namespace mu
{

	//---------------------------------------------------------------------------------------------
	// Static initialisation
	//---------------------------------------------------------------------------------------------
    FNodeType NodeImageParameter::Private::s_type = FNodeType(Node::EType::ImageParameter, NodeImage::GetStaticType() );


	//---------------------------------------------------------------------------------------------
	//!
	//---------------------------------------------------------------------------------------------

    MUTABLE_IMPLEMENT_NODE( NodeImageParameter )


	//---------------------------------------------------------------------------------------------
	// Own Interface
	//---------------------------------------------------------------------------------------------
    void NodeImageParameter::SetName( const FString& Name )
	{
		m_pD->Name = Name;
	}


	//---------------------------------------------------------------------------------------------
	void NodeImageParameter::SetUid(const FString& Uid)
	{
		m_pD->UID = Uid;
	}

	
	//---------------------------------------------------------------------------------------------
	void NodeImageParameter::SetDefaultValue(FName Value)
	{
    	m_pD->DefaultValue = Value;
	}


	//---------------------------------------------------------------------------------------------
	void NodeImageParameter::SetRangeCount(int i)
	{
		check(i >= 0);
		m_pD->Ranges.SetNum(i);
	}


	//---------------------------------------------------------------------------------------------
	void NodeImageParameter::SetRange(int i, NodeRangePtr pRange)
	{
		check(i >= 0 && i<int(m_pD->Ranges.Num()));
		if (i >= 0 && i<int(m_pD->Ranges.Num()))
		{
			m_pD->Ranges[i] = pRange;
		}
	}

}


