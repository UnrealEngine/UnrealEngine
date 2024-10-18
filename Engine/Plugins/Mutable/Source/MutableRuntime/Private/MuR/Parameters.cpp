// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuR/Parameters.h"

#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Model.h"
#include "MuR/ModelPrivate.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Serialisation.h"
#include "MuR/SerialisationPrivate.h"
#include "MuR/System.h"


namespace mu
{
    MUTABLE_IMPLEMENT_ENUM_SERIALISABLE(EParameterType)              
    MUTABLE_IMPLEMENT_ENUM_SERIALISABLE(EProjectorType)

	
	//---------------------------------------------------------------------------------------------
	Parameters::Parameters()
	{
		m_pD = new Private();
	}


	//---------------------------------------------------------------------------------------------
	Parameters::~Parameters()
	{
        check( m_pD );
		delete m_pD;
		m_pD = 0;
	}


	//---------------------------------------------------------------------------------------------
	void Parameters::Serialise( const Parameters* p, OutputArchive& arch )
	{
		arch << *p->m_pD;
    }


	//---------------------------------------------------------------------------------------------
	ParametersPtr Parameters::StaticUnserialise( InputArchive& arch )
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		ParametersPtr pResult = new Parameters();
		arch >> *pResult->m_pD;
		return pResult;
	}


	//---------------------------------------------------------------------------------------------
	Parameters::Private* Parameters::GetPrivate() const
	{
		return m_pD;
	}


	//---------------------------------------------------------------------------------------------
	ParametersPtr Parameters::Clone() const
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		ParametersPtr pRes = new Parameters();

		pRes->m_pD->m_pModel = m_pD->m_pModel;
		pRes->m_pD->m_values = m_pD->m_values;
		pRes->m_pD->m_multiValues = m_pD->m_multiValues;

		return pRes;
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::GetCount() const
	{
		return (int32)m_pD->m_values.Num();
	}


	//---------------------------------------------------------------------------------------------
	const FString& Parameters::GetName( int32 index ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( index>=0 && index<(int32)program.m_parameters.Num() );

		return program.m_parameters[index].m_name;
	}


	//---------------------------------------------------------------------------------------------
	const FGuid& Parameters::GetUid( int32 index ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( index>=0 && index<(int32)program.m_parameters.Num() );

		return program.m_parameters[index].m_uid;
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::Find( const FString& strName ) const
	{
		return m_pD->Find( strName );
	}


	//---------------------------------------------------------------------------------------------
	EParameterType Parameters::GetType( int32 index ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( index>=0 && index<(int32)program.m_parameters.Num() );

		return program.m_parameters[index].m_type;
	}


    //---------------------------------------------------------------------------------------------
    Ptr<RangeIndex> Parameters::NewRangeIndex( int32 paramIndex ) const
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
        check( paramIndex>=0 && paramIndex<int32(program.m_parameters.Num()) );
        Ptr<RangeIndex> range;

        if ( paramIndex>=0 && paramIndex<int32(program.m_parameters.Num()) )
        {
            size_t rangeCount = program.m_parameters[paramIndex].m_ranges.Num();
            if ( rangeCount>0 )
            {
                range = new RangeIndex;
                range->m_pD->m_pParameters = this;
                range->m_pD->m_parameter = paramIndex;
                range->m_pD->m_values.SetNumZeroed( rangeCount );
            }
        }

        return range;
    }


    //---------------------------------------------------------------------------------------------
    int32 Parameters::GetValueCount( int32 paramIndex ) const
    {
        if (paramIndex<0 || paramIndex >= int32(m_pD->m_multiValues.Num()) )
        {
            return 0;
        }

        return int32( m_pD->m_multiValues[paramIndex].Num() );
    }


    //---------------------------------------------------------------------------------------------
    Ptr<RangeIndex> Parameters::GetValueIndex( int32 paramIndex, int32 valueIndex ) const
    {
        if (paramIndex<0 || paramIndex >= int32(m_pD->m_multiValues.Num()) )
        {
            return nullptr;
        }

        if (valueIndex<0 || valueIndex >= int32(m_pD->m_multiValues[paramIndex].Num()) )
        {
            return nullptr;
        }

		TMap< TArray<int32>, FParameterValue >::TRangedForIterator it = m_pD->m_multiValues[paramIndex].begin();
        for ( int32 i=0; i<valueIndex; ++i )
        {
            ++it;
        }

        Ptr<RangeIndex> result = NewRangeIndex( paramIndex );
        result->m_pD->m_values = it->Key;

        return result;
    }


    //---------------------------------------------------------------------------------------------
    void Parameters::ClearAllValues( int32 paramIndex )
    {
        if (paramIndex<0 || paramIndex >= int32(m_pD->m_multiValues.Num()) )
        {
            return;
        }

        m_pD->m_multiValues[paramIndex].Empty();
    }


	//---------------------------------------------------------------------------------------------
    bool Parameters::GetBoolValue( int32 index,
                                   const Ptr<const RangeIndex>& pos ) const
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
        check( GetType(index)==EParameterType::Bool );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Bool )
        {
            return false;
        }

        // Single value case
        if (!pos)
        {
            // Return the single value
            return m_pD->m_values[index].Get<FParamBoolType>();
        }

        // Multivalue case
        check( pos->m_pD->m_parameter==index );

        if ( index<int32(m_pD->m_multiValues.Num()))
        {
            const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find(pos->m_pD->m_values);
            if (it)
            {
                return it->Get<FParamBoolType>();
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
        return m_pD->m_values[index].Get<FParamBoolType>();
	}


	//---------------------------------------------------------------------------------------------
    void Parameters::SetBoolValue( int32 index, bool value,
                                   const Ptr<const RangeIndex>& pos )
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
		check( GetType(index)== EParameterType::Bool );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Bool )
        {
            return;
        }

        // Single value case
        if (!pos)
        {
            // Clear multivalue, if set.
            if (index<int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues[index].Empty();
            }

            m_pD->m_values[index].Set<FParamBoolType>(value);
        }

        // Multivalue case
        else
        {
            check( pos->m_pD->m_parameter==index );

            if ( index>=int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues.SetNum(index+1);
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd(pos->m_pD->m_values);
            it.Set<FParamBoolType>(value);
        }
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::GetIntPossibleValueCount( int32 paramIndex ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( paramIndex>=0 && paramIndex<(int32)program.m_parameters.Num() );
		return (int32)program.m_parameters[paramIndex].m_possibleValues.Num();
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::GetIntPossibleValue( int32 paramIndex, int32 valueIndex ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( paramIndex>=0
				&& paramIndex<(int32)program.m_parameters.Num() );
		check( valueIndex>=0
				&& valueIndex<(int32)program.m_parameters[paramIndex].m_possibleValues.Num() );

		return (int32)program.m_parameters[paramIndex].m_possibleValues[valueIndex].m_value;
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::GetIntValueIndex(int32 paramIndex, const FString& ValueName) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check(paramIndex >= 0
			&& paramIndex < (int32)program.m_parameters.Num());

		int32 result = -1;
		for (size_t v = 0; v < program.m_parameters[paramIndex].m_possibleValues.Num(); ++v)
		{
			if (program.m_parameters[paramIndex].m_possibleValues[v].m_name == ValueName)
			{
				result = (int32)v;
				break;
			}
		}
		return result;
	}


	//---------------------------------------------------------------------------------------------
	int32 Parameters::GetIntValueIndex(int32 paramIndex, int32 Value) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check(paramIndex >= 0
			&& paramIndex < (int32)program.m_parameters.Num());

		for (size_t v = 0; v < program.m_parameters[paramIndex].m_possibleValues.Num(); ++v)
		{
			if (program.m_parameters[paramIndex].m_possibleValues[v].m_value == Value)
			{
				return (int32)v;
			}
		}
		return -1;
	}


	//---------------------------------------------------------------------------------------------
	const FString& Parameters::GetIntPossibleValueName( int32 paramIndex, int32 valueIndex ) const
	{
		const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
		check( paramIndex>=0
				&& paramIndex<(int32)program.m_parameters.Num() );
		check( valueIndex>=0
				&& valueIndex<(int32)program.m_parameters[paramIndex].m_possibleValues.Num() );

		return program.m_parameters[paramIndex].m_possibleValues[valueIndex].m_name;
	}


	//---------------------------------------------------------------------------------------------
    int32 Parameters::GetIntValue( int32 index, const Ptr<const RangeIndex>& pos ) const
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
		check( GetType(index)== EParameterType::Int );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Int )
        {
            return 0;
        }

        // Single value case
        if (!pos)
        {
            // Return the single value
            return m_pD->m_values[index].Get<FParamIntType>();
        }

        // Multivalue case
        check( pos->m_pD->m_parameter==index );

        if ( index<int32(m_pD->m_multiValues.Num()))
        {
            const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find(pos->m_pD->m_values);
            if (it)
            {
                return it->Get<FParamIntType>();
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
        return m_pD->m_values[index].Get<FParamIntType>();
    }


	//---------------------------------------------------------------------------------------------
    void Parameters::SetIntValue( int32 index, int32 value,
                                  const Ptr<const RangeIndex>& pos )
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
		check( GetType(index)== EParameterType::Int );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Int )
        {
            return;
        }

        // Single value case
        if (!pos)
        {
            // Clear multivalue, if set.
            if (index<int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues[index].Empty();
            }

            m_pD->m_values[index].Set<FParamIntType>(value);
        }

        // Multivalue case
        else
        {
            check( pos->m_pD->m_parameter==index );

            if ( index>=int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues.SetNum(index+1);
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd(pos->m_pD->m_values);
            it.Set<FParamIntType>(value);
        }
    }


	//---------------------------------------------------------------------------------------------
    float Parameters::GetFloatValue( int32 index,
                                     const Ptr<const RangeIndex>& pos ) const
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
		check( GetType(index)== EParameterType::Float );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Float )
        {
            return 0.0f;
        }

        // Single value case
        if (!pos)
        {
            // Return the single value
            return m_pD->m_values[index].Get<FParamFloatType>();
        }

        // Multivalue case
        check( pos->m_pD->m_parameter==index );

        if ( index<int32(m_pD->m_multiValues.Num()))
        {
            const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find(pos->m_pD->m_values);
            if (it)
            {
                return it->Get<FParamFloatType>();
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
        return m_pD->m_values[index].Get<FParamFloatType>();
    }


	//---------------------------------------------------------------------------------------------
    void Parameters::SetFloatValue( int32 index, float value,
                                    const Ptr<const RangeIndex>& pos )
	{
		check( index>=0 && index<(int32)m_pD->m_values.Num() );
		check( GetType(index)== EParameterType::Float );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Float )
        {
            return;
        }

        // Single value case
        if (!pos)
        {
            // Clear multivalue, if set.
            if (index<int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues[index].Empty();
            }

            m_pD->m_values[index].Set<FParamFloatType>(value);
        }

        // Multivalue case
        else
        {
            check( pos->m_pD->m_parameter==index );

            if ( index>=int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues.SetNum(index+1);
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd(pos->m_pD->m_values);
            it.Set<FParamFloatType>(value);
        }
    }


    //---------------------------------------------------------------------------------------------
    void Parameters::GetColourValue( int32 index, FVector4f& OutValue, const Ptr<const RangeIndex>& pos ) const
    {
        check( index>=0 && index<(int32)m_pD->m_values.Num() );
        check( GetType(index)== EParameterType::Color );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Color )
        {
            return;
        }

        // Single value case
        if (!pos)
        {
			OutValue = m_pD->m_values[index].Get<FParamColorType>();
            return;
        }

        // Multivalue case
        check( pos->m_pD->m_parameter==index );

        if ( index<int32(m_pD->m_multiValues.Num()))
        {
            const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find(pos->m_pD->m_values);
            if (it)
            {
				OutValue = it->Get<FParamColorType>();
                return;
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
		OutValue = m_pD->m_values[index].Get<FParamColorType>();
        return;
    }


    //---------------------------------------------------------------------------------------------
    void Parameters::SetColourValue( int32 index, FVector4f InValue, const Ptr<const RangeIndex>& pos )
    {
        check( index>=0 && index<(int32)m_pD->m_values.Num() );
        check( GetType(index)== EParameterType::Color );

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Color )
        {
            return;
        }

        // Single value case
        if (!pos)
        {
            // Clear multivalue, if set.
            if (index<int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues[index].Empty();
            }

        	m_pD->m_values[index].Set<FParamColorType>(InValue);
        }

        // Multivalue case
        else
        {
            check( pos->m_pD->m_parameter==index );

            if ( index>=int32(m_pD->m_multiValues.Num()))
            {
                m_pD->m_multiValues.SetNum(index+1);
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd(pos->m_pD->m_values);

        	it.Set<FParamColorType>(InValue);
        }
    }


    //---------------------------------------------------------------------------------------------
	FName Parameters::GetImageValue( int32 index, const Ptr<const RangeIndex>& pos ) const
    {
        check( index >= 0 && index < (int32)m_pD->m_values.Num() );
        check( GetType( index ) == EParameterType::Image );

		// Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_pD->m_values.Num()
             ||
             GetType(index) != EParameterType::Image )
        {
            return {};
        }
		
		// Single value case
		if (!pos)
		{
			return m_pD->m_values[index].Get<FParamImageType>();
		}

		// Multivalue case
		check(pos->m_pD->m_parameter == index);

		if (index < int32(m_pD->m_multiValues.Num()))
		{
			const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find(pos->m_pD->m_values);
			if (it)
			{
				return it->Get<FParamImageType>();
			}
		}

		// Multivalue parameter, but no multivalue set. Return single value.
		return m_pD->m_values[index].Get<FParamImageType>();

    }


    //---------------------------------------------------------------------------------------------
    void Parameters::SetImageValue( int32 index, FName id, const Ptr<const RangeIndex>& pos )
    {
        check( index >= 0 && index < (int32)m_pD->m_values.Num() );
        check( GetType( index ) == EParameterType::Image );

		// Single value case
		if (!pos)
		{
			m_pD->m_values[index].Set<FParamImageType>(id);
		}

		// Multivalue case
		else
		{
			check(pos->m_pD->m_parameter == index);

			if (index >= int32(m_pD->m_multiValues.Num()))
			{
				m_pD->m_multiValues.SetNum(index + 1);
			}

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd(pos->m_pD->m_values);
			it.Set<FParamImageType>(id);
		}
    }


    //---------------------------------------------------------------------------------------------
    void Parameters::GetStringValue( int32 index, FString& OutValue, const Ptr<const RangeIndex>& pos ) const
    {
        check( index >= 0 && index < (int32)m_pD->m_values.Num() );
        check( GetType( index ) == EParameterType::String );

        // Early out in case of invalid parameters
        if ( index < 0 || index >= (int32)m_pD->m_values.Num() ||
             GetType( index ) != EParameterType::String )
        {
            OutValue = TEXT("");
			return;
        }

        // Single value case
        if ( !pos )
        {
            // Return the single value
			OutValue = m_pD->m_values[index].Get<FParamStringType>();
            return;
        }

        // Multivalue case
        check( pos->m_pD->m_parameter == index );

        if ( index < int32( m_pD->m_multiValues.Num() ) )
        {
            const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			const FParameterValue* it = m.Find( pos->m_pD->m_values );
            if ( it )
            {
				OutValue = it->Get<FParamStringType>();
                return;
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
		OutValue = m_pD->m_values[index].Get<FParamStringType>();
        return;
    }


    //---------------------------------------------------------------------------------------------
    void Parameters::SetStringValue( int32 index, const FString& Value, const Ptr<const RangeIndex>& pos )
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        check( index >= 0 && index < (int32)m_pD->m_values.Num() );
        check( GetType( index ) == EParameterType::Float );

        // Early out in case of invalid parameters
        if ( index < 0 || index >= (int32)m_pD->m_values.Num() ||
             GetType( index ) != EParameterType::Float )
        {
            return;
        }

        // Single value case
        if ( !pos )
        {
            // Clear multivalue, if set.
            if ( index < int32( m_pD->m_multiValues.Num() ) )
            {
                m_pD->m_multiValues[index].Empty();
            }

        	m_pD->m_values[index].Set<FParamStringType>(Value);
        }

        // Multivalue case
        else
        {
            check( pos->m_pD->m_parameter == index );

            if ( index >= int32( m_pD->m_multiValues.Num() ) )
            {
                m_pD->m_multiValues.SetNum( index + 1 );
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
			FParameterValue& it = m.FindOrAdd( pos->m_pD->m_values );
        	it.Set<FParamStringType>(Value);
        }
    }

    void Parameters::GetMatrixValue(int32 index, FMatrix44f& OutValue, const Ptr<const RangeIndex>& pos) const
    {
    	check( index >= 0 && index < (int32)m_pD->m_values.Num() );
    	check( GetType( index ) == EParameterType::Matrix );

    	// Early out in case of invalid parameters
    	if ( index < 0 || index >= (int32)m_pD->m_values.Num() ||
			 GetType( index ) != EParameterType::Matrix )
    	{
    		OutValue = FMatrix44f::Identity;
    		return;
    	}

    	// Single value case
    	if ( !pos )
    	{
    		// Return the single value
    		OutValue = m_pD->m_values[index].Get<FParamMatrixType>();
    		return;
    	}

    	// Multivalue case
    	check( pos->m_pD->m_parameter == index );

    	if ( index < int32( m_pD->m_multiValues.Num() ) )
    	{
    		const TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
    		const FParameterValue* it = m.Find( pos->m_pD->m_values );
    		if ( it )
    		{
    			OutValue = it->Get<FParamMatrixType>();
    			return;
    		}
    	}

    	// Multivalue parameter, but no multivalue set. Return single value.
    	OutValue = m_pD->m_values[index].Get<FParamMatrixType>();
    }

    void Parameters::SetMatrixValue(int32 index, const FMatrix44f& Value, const Ptr<const RangeIndex>& pos)
    {
    	LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

    	check( index >= 0 && index < (int32)m_pD->m_values.Num() );
    	check( GetType( index ) == EParameterType::Matrix );

    	// Early out in case of invalid parameters
    	if ( index < 0 || index >= (int32)m_pD->m_values.Num() ||
			 GetType( index ) != EParameterType::Matrix )
    	{
    		return;
    	}

    	// Single value case
    	if ( !pos )
    	{
    		// Clear multivalue, if set.
    		if ( index < int32( m_pD->m_multiValues.Num() ) )
    		{
    			m_pD->m_multiValues[index].Empty();
    		}

    		m_pD->m_values[index].Set<FParamMatrixType>(Value);
    	}

    	// Multivalue case
    	else
    	{
    		check( pos->m_pD->m_parameter == index );

    		if ( index >= int32( m_pD->m_multiValues.Num() ) )
    		{
    			m_pD->m_multiValues.SetNum( index + 1 );
    		}

    		TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[index];
    		FParameterValue& it = m.FindOrAdd( pos->m_pD->m_values );
    		it.Set<FParamMatrixType>(Value);
    	}
    }


    //---------------------------------------------------------------------------------------------
    FProjector Parameters::Private::GetProjectorValue( int32 index, const Ptr<const RangeIndex>& pos ) const
    {

        const FProgram& program = m_pModel->GetPrivate()->m_program;

        // Early out in case of invalid parameters
        if ( index < 0
             ||
             index >= (int32)m_values.Num()
			 || 
			 index >= (int32)program.m_parameters.Num()
             ||
             program.m_parameters[index].m_type != EParameterType::Projector )
        {
			check(false);
            return FProjector();
        }

        const FProjector* result = nullptr;

        // Single value case
        if (!pos)
        {
            // Return the single value
            result = &m_values[index].Get<FParamProjectorType>();
        }

        // Multivalue case
        if (!result)
        {
            check( pos->m_pD->m_parameter==index );

            if ( index<m_multiValues.Num())
            {
                const FParameterValue* it = m_multiValues[index].Find(pos->m_pD->m_values);
                if (it)
                {
                    result = &it->Get<FParamProjectorType>();
                }
            }
        }

        // Multivalue parameter, but no multivalue set. Return single value.
        if (!result)
        {
            result = &m_values[index].Get<FParamProjectorType>();
        }

        return *result;
    }


	//---------------------------------------------------------------------------------------------
	void Parameters::GetProjectorValue( int32 ParameterIndex,
		EProjectorType* OutType,
		FVector3f* OutPos,
		FVector3f* OutDir,
		FVector3f* OutUp,
		FVector3f* OutScale,
		float* OutProjectionAngle,
		const Ptr<const RangeIndex>& pos ) const
	{
		check(ParameterIndex >=0 && ParameterIndex <m_pD->m_values.Num() );
		check( GetType(ParameterIndex)== EParameterType::Projector );

        // Early out in case of invalid parameters
        if (ParameterIndex < 0
             ||
			ParameterIndex >= m_pD->m_values.Num()
             ||
             GetType(ParameterIndex) != EParameterType::Projector )
        {
            return;
        }

        FProjector result = m_pD->GetProjectorValue(ParameterIndex, pos );

        // Copy results
        if (OutType) *OutType = result.type;

        if (OutPos) *OutPos = result.position;
        if (OutDir) *OutDir = result.direction;
        if (OutUp) *OutUp = result.up;
        if (OutScale) *OutScale = result.scale;

        if (OutProjectionAngle) *OutProjectionAngle = result.projectionAngle;
    }


	//---------------------------------------------------------------------------------------------
	void Parameters::SetProjectorValue( int32 ParameterIndex,
		const FVector3f& pos,
		const FVector3f& dir,
		const FVector3f& up,
		const FVector3f& scale,
        float projectionAngle,
        const Ptr<const RangeIndex>& RangePosition)
	{
		check(ParameterIndex >=0 && ParameterIndex <m_pD->m_values.Num() );
		check( GetType(ParameterIndex)== EParameterType::Projector );

        // Early out in case of invalid parameters
        if (ParameterIndex < 0
             ||
			ParameterIndex >= m_pD->m_values.Num()
             ||
             GetType(ParameterIndex) != EParameterType::Projector )
        {
            return;
        }

	    // Parameters cannot change the projector type anymore
		FProjector Value;
        Value.type = EProjectorType::Count;
        if (m_pD->m_pModel)
        {
            const FProgram& program = m_pD->m_pModel->GetPrivate()->m_program;
            const FProjector& Projector = program.m_parameters[ParameterIndex].m_defaultValue.Get<FParamProjectorType>();
            Value.type = Projector.type;
        }

        Value.position = pos;
        Value.direction = dir;
        Value.up = up;        
        Value.scale = scale;

        Value.projectionAngle = projectionAngle;
		
        // Single value case
        if (!RangePosition)
        {
            // Clear multivalue, if set.
            if (ParameterIndex<m_pD->m_multiValues.Num())
            {
                m_pD->m_multiValues[ParameterIndex].Empty();
            }

            m_pD->m_values[ParameterIndex].Set<FParamProjectorType>(Value);
        }

        // Multivalue case
        else
        {
            check(RangePosition->m_pD->m_parameter== ParameterIndex);

            if (ParameterIndex >=m_pD->m_multiValues.Num())
            {
                m_pD->m_multiValues.SetNum(ParameterIndex+1);
            }

			TMap< TArray<int32>, FParameterValue >& m = m_pD->m_multiValues[ParameterIndex];
			FParameterValue& it = m.FindOrAdd(RangePosition->m_pD->m_values);
            it.Set<FParamProjectorType>(Value);
        }
    }


    //---------------------------------------------------------------------------------------------
    bool Parameters::HasSameValue( int32 thisParamIndex,
                                   const ParametersPtrConst& other,
                                   int32 otherParamIndex ) const
    {
        if ( GetType(thisParamIndex) != other->GetType(otherParamIndex) )
        {
            return false;
        }

        if ( !(m_pD->m_values[thisParamIndex]==other->m_pD->m_values[otherParamIndex] ) )
        {
            return false;
        }

        size_t thisNumMultiValues = 0;
        bool thisHasMultiValues = int32(m_pD->m_multiValues.Num()) > thisParamIndex;
        if (thisHasMultiValues)
        {
            thisNumMultiValues = m_pD->m_multiValues[thisParamIndex].Num();
        }

        size_t otherNumMultiValues = 0;
        bool otherHasMultiValues = int32(other->m_pD->m_multiValues.Num()) > otherParamIndex;
        if (otherHasMultiValues)
        {
            otherNumMultiValues = other->m_pD->m_multiValues[otherParamIndex].Num();
        }

        if ( thisNumMultiValues != otherNumMultiValues )
        {
            return false;
        }

        if ( thisHasMultiValues
             &&
             otherHasMultiValues
             &&
             !(m_pD->m_multiValues[thisParamIndex]==other->m_pD->m_multiValues[otherParamIndex] ))
        {
            return false;
        }

        return true;
    }


	//---------------------------------------------------------------------------------------------
	int32 Parameters::Private::Find( const FString& Name ) const
	{
		const FProgram& program = m_pModel->GetPrivate()->m_program;

		int32 result = -1;

		for( int32 i=0; result<0 && i<(int32)program.m_parameters.Num(); ++i )
		{
			const FParameterDesc& p = program.m_parameters[i];

			if (p.m_name == Name)
			{
				result = i;
			}
		}

		return result;
	}


    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    //---------------------------------------------------------------------------------------------
    RangeIndex::RangeIndex()
    {
        m_pD = new Private();
    }


    //---------------------------------------------------------------------------------------------
    RangeIndex::~RangeIndex()
    {
        check( m_pD );
        delete m_pD;
        m_pD = 0;
    }


    //---------------------------------------------------------------------------------------------
    RangeIndex::Private* RangeIndex::GetPrivate() const
    {
        return m_pD;
    }


    //---------------------------------------------------------------------------------------------
    int32 RangeIndex::GetRangeCount() const
    {
        return int32( m_pD->m_values.Num() );
    }


    //---------------------------------------------------------------------------------------------
    const FString& RangeIndex::GetRangeName( int32 index ) const
    {
        check( index >= 0 && index < GetRangeCount() );
        check( index < int32(m_pD->m_pParameters->GetPrivate()->m_values.Num()) );
        TSharedPtr<const Model> pModel = m_pD->m_pParameters->GetPrivate()->m_pModel;
        check(pModel);
        check( index < int32(pModel->GetPrivate()->m_program.m_ranges.Num()) );

        return pModel->GetPrivate()->m_program.m_ranges[index].m_name;
    }


    //---------------------------------------------------------------------------------------------
    const FString& RangeIndex::GetRangeUid( int32 index ) const
    {
        check( index >= 0 && index < GetRangeCount() );
        check( index < int32(m_pD->m_pParameters->GetPrivate()->m_values.Num()) );
		TSharedPtr<const Model> pModel = m_pD->m_pParameters->GetPrivate()->m_pModel;
		check(pModel);
        check( index < int32(pModel->GetPrivate()->m_program.m_ranges.Num()) );

        return pModel->GetPrivate()->m_program.m_ranges[index].m_uid;
    }


    //---------------------------------------------------------------------------------------------
    void RangeIndex::SetPosition( int32 index, int32 position )
    {
        check( index >= 0 && index < GetRangeCount() );
        if ( index >= 0 && index < GetRangeCount() )
        {
            m_pD->m_values[index] = position;
        }
    }


    //---------------------------------------------------------------------------------------------
    int32 RangeIndex::GetPosition( int32 index ) const
    {
        check( index >= 0 && index < GetRangeCount() );
        if ( index >= 0 && index < GetRangeCount() )
        {
            return m_pD->m_values[index];
        }
        return 0;
    }

}

