// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuT/NodeScalarEnumParameter.h"

#include "Misc/AssertionMacros.h"
#include "MuT/NodePrivate.h"
#include "MuT/NodeScalarEnumParameterPrivate.h"


namespace mu
{

	//---------------------------------------------------------------------------------------------
	// Static initialisation
	//---------------------------------------------------------------------------------------------
	FNodeType NodeScalarEnumParameter::Private::s_type = FNodeType(Node::EType::ScalarEnumParameter, NodeScalar::GetStaticType() );


	//---------------------------------------------------------------------------------------------
	//!
	//---------------------------------------------------------------------------------------------

	MUTABLE_IMPLEMENT_NODE( NodeScalarEnumParameter )


	//---------------------------------------------------------------------------------------------
	const FString& NodeScalarEnumParameter::GetName() const
	{
		return m_pD->Name;
	}


	//---------------------------------------------------------------------------------------------
	void NodeScalarEnumParameter::SetName( const FString& strName )
	{
		m_pD->Name = strName;
	}


	const FString& NodeScalarEnumParameter::GetUid() const
	{
		return m_pD->UID;
	}


	//---------------------------------------------------------------------------------------------
	void NodeScalarEnumParameter::SetUid( const FString& strUid )
	{
		m_pD->UID = strUid;
	}


	//---------------------------------------------------------------------------------------------
	int NodeScalarEnumParameter::GetDefaultValueIndex() const
	{
		return m_pD->DefaultValue;
	}


	//---------------------------------------------------------------------------------------------
	void NodeScalarEnumParameter::SetDefaultValueIndex( int i )
	{
		m_pD->DefaultValue = i;
	}


	//---------------------------------------------------------------------------------------------
	void NodeScalarEnumParameter::SetValueCount( int i )
	{
		m_pD->Options.SetNum(i);
	}


	//---------------------------------------------------------------------------------------------
	int NodeScalarEnumParameter::GetValueCount() const
	{
		return (int)m_pD->Options.Num();
	}


	//---------------------------------------------------------------------------------------------
	void NodeScalarEnumParameter::SetValue( int i, float value, const FString& strName )
	{
		check( i>=0 && i<(int)m_pD->Options.Num() );
		m_pD->Options[i].name = strName;
		m_pD->Options[i].value = value;
	}


    //---------------------------------------------------------------------------------------------
    void NodeScalarEnumParameter::SetRangeCount( int i )
    {
        check(i>=0);
        m_pD->Ranges.SetNum(i);
    }


    //---------------------------------------------------------------------------------------------
    void NodeScalarEnumParameter::SetRange( int i, NodeRangePtr pRange )
    {
        check( i>=0 && i<int(m_pD->Ranges.Num()) );
        if ( i>=0 && i<int(m_pD->Ranges.Num()) )
        {
            m_pD->Ranges[i] = pRange;
        }
    }

}


