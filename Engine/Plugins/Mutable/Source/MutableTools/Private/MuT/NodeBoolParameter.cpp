// Copyright Epic Games, Inc. All Rights Reserved.


#include "Misc/AssertionMacros.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuT/Node.h"
#include "MuT/NodeBool.h"
#include "MuT/NodeBoolPrivate.h"
#include "MuT/NodePrivate.h"
#include "MuT/NodeRange.h"


namespace mu
{

	//---------------------------------------------------------------------------------------------
	// Static initialisation
	//---------------------------------------------------------------------------------------------
	FNodeType NodeBoolParameter::Private::s_type = FNodeType(Node::EType::BoolParameter, NodeBool::GetStaticType() );


	//---------------------------------------------------------------------------------------------
	//!
	//---------------------------------------------------------------------------------------------

	MUTABLE_IMPLEMENT_NODE( NodeBoolParameter );


	//---------------------------------------------------------------------------------------------
	// Own Interface
	//---------------------------------------------------------------------------------------------
	void NodeBoolParameter::SetName( const FString& strName )
	{
		m_pD->Name = strName;
	}


	//---------------------------------------------------------------------------------------------
	void NodeBoolParameter::SetDefaultValue( bool v )
	{
		m_pD->DefaultValue = v;
	}


    //---------------------------------------------------------------------------------------------
    void NodeBoolParameter::SetRangeCount( int i )
    {
        check(i>=0);
        m_pD->Ranges.SetNum(i);
    }


    //---------------------------------------------------------------------------------------------
    void NodeBoolParameter::SetRange( int i, NodeRangePtr pRange )
    {
        check( i>=0 && i<int(m_pD->Ranges.Num()) );
        if ( i>=0 && i<int(m_pD->Ranges.Num()) )
        {
            m_pD->Ranges[i] = pRange;
        }
    }

}


