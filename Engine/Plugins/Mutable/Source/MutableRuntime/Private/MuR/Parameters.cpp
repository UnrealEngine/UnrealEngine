// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuR/Parameters.h"

#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"
#include "MuR/Model.h"
#include "MuR/Material.h"
#include "MuR/Parameters.h"
#include "MuR/Serialisation.h"
#include "MuR/Serialisation.h"
#include "MuR/System.h"


namespace UE::Mutable::Private
{
    MUTABLE_IMPLEMENT_ENUM_SERIALISABLE(EParameterType)
    MUTABLE_IMPLEMENT_ENUM_SERIALISABLE(EProjectorType)


	void FParameters::Serialise( const FParameters* p, FOutputArchive& arch )
	{
		arch << *p;
    }


	TSharedPtr<FParameters> FParameters::StaticUnserialise( FInputArchive& arch )
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		TSharedPtr<FParameters> pResult = MakeShared<FParameters>();
		arch >> *pResult;
		return pResult;
	}


	void FParameters::Serialise(FOutputArchive& Arch) const
	{
    	Arch << Values;
	}


	void FParameters::Unserialise(FInputArchive& Arch)
	{
		Arch >> Values;
	}


	TSharedPtr<FParameters> FParameters::Clone() const
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		TSharedPtr<FParameters> pRes = MakeShared<FParameters>();

		pRes->Model = Model;
		pRes->Values = Values;

		return pRes;
	}


	int32 FParameters::GetCount() const
	{
		return (int32)Values.Num();
	}


	const FString& FParameters::GetName( int32 Index ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( Index>=0 && Index<(int32)Program.Parameters.Num() );

		return Program.Parameters[Index].Name;
	}


	const FGuid& FParameters::GetUid( int32 Index ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( Index>=0 && Index<Program.Parameters.Num() );

		return Program.Parameters[Index].UID;
	}


	int32 FParameters::Find( const FString& Name ) const
	{
    	const FProgram& Program = Model->GetProgram();

    	int32 result = -1;

    	for( int32 i=0; result<0 && i<(int32)Program.Parameters.Num(); ++i )
    	{
    		const FParameterDesc& p = Program.Parameters[i];

    		if (p.Name == Name)
    		{
    			result = i;
    		}
    	}

    	return result;
	}


	EParameterType FParameters::GetType( int32 Index ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( Index>=0 && Index<Program.Parameters.Num() );

		return Program.Parameters[Index].Type;
	}


    bool FParameters::GetBoolValue( int32 Index ) const
	{
		check( Index>=0 && Index<(int32)Values.Num() );
        check( GetType(Index)==EParameterType::Bool );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Bool )
        {
            return false;
        }

        return Values[Index].Get<FParamBoolType>();
	}


    void FParameters::SetBoolValue( int32 Index, bool value )
	{
		check( Index>=0 && Index<(int32)Values.Num() );
		check( GetType(Index)== EParameterType::Bool );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Bool )
        {
            return;
        }

        Values[Index].Set<FParamBoolType>(value);
	}


	int32 FParameters::GetIntPossibleValueCount( int32 ParamIndex ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( ParamIndex>=0 && ParamIndex<(int32)Program.Parameters.Num() );
		return (int32)Program.Parameters[ParamIndex].PossibleValues.Num();
	}


	int32 FParameters::GetIntPossibleValue( int32 ParamIndex, int32 valueIndex ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( ParamIndex>=0
				&& ParamIndex<(int32)Program.Parameters.Num() );
		check( valueIndex>=0
				&& valueIndex<(int32)Program.Parameters[ParamIndex].PossibleValues.Num() );

		return (int32)Program.Parameters[ParamIndex].PossibleValues[valueIndex].Value;
	}


	int32 FParameters::GetIntValueIndex(int32 ParamIndex, const FString& ValueName) const
	{
		const FProgram& Program = Model->GetProgram();
		check(ParamIndex >= 0
			&& ParamIndex < (int32)Program.Parameters.Num());

		int32 result = -1;
		for (size_t v = 0; v < Program.Parameters[ParamIndex].PossibleValues.Num(); ++v)
		{
			if (Program.Parameters[ParamIndex].PossibleValues[v].Name == ValueName)
			{
				result = (int32)v;
				break;
			}
		}
		return result;
	}


	int32 FParameters::GetIntValueIndex(int32 ParamIndex, int32 Value) const
	{
		const FProgram& Program = Model->GetProgram();
		check(ParamIndex >= 0
			&& ParamIndex < (int32)Program.Parameters.Num());

		for (size_t v = 0; v < Program.Parameters[ParamIndex].PossibleValues.Num(); ++v)
		{
			if (Program.Parameters[ParamIndex].PossibleValues[v].Value == Value)
			{
				return (int32)v;
			}
		}
		return -1;
	}


	const FString& FParameters::GetIntPossibleValueName( int32 ParamIndex, int32 valueIndex ) const
	{
		const FProgram& Program = Model->GetProgram();
		check( ParamIndex>=0
				&& ParamIndex<(int32)Program.Parameters.Num() );
		check( valueIndex>=0
				&& valueIndex<(int32)Program.Parameters[ParamIndex].PossibleValues.Num() );

		return Program.Parameters[ParamIndex].PossibleValues[valueIndex].Name;
	}


    int32 FParameters::GetIntValue( int32 Index ) const
	{
		check( Index>=0 && Index<(int32)Values.Num() );
		check( GetType(Index)== EParameterType::Int );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Int )
        {
            return 0;
        }

        return Values[Index].Get<FParamIntType>();
    }


    void FParameters::SetIntValue( int32 Index, int32 value )
	{
		check( Index>=0 && Index<(int32)Values.Num() );
		check( GetType(Index)== EParameterType::Int );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Int )
        {
            return;
        }

        Values[Index].Set<FParamIntType>(value);
    }


    float FParameters::GetFloatValue( int32 Index ) const
	{
		check( Index>=0 && Index<(int32)Values.Num() );
		check( GetType(Index)== EParameterType::Float );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Float )
        {
            return 0.0f;
        }

        return Values[Index].Get<FParamFloatType>();
    }


    void FParameters::SetFloatValue( int32 Index, float value )
	{
		check( Index>=0 && Index<(int32)Values.Num() );
		check( GetType(Index)== EParameterType::Float );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Float )
        {
            return;
        }

        Values[Index].Set<FParamFloatType>(value);
    }


    void FParameters::GetColorValue( int32 Index, FVector4f& OutValue ) const
    {
        check( Index>=0 && Index<(int32)Values.Num() );
        check( GetType(Index)== EParameterType::Color );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Color )
        {
            return;
        }

		OutValue = Values[Index].Get<FParamColorType>();
    }


    void FParameters::SetColorValue( int32 Index, FVector4f InValue )
    {
        check( Index>=0 && Index<(int32)Values.Num() );
        check( GetType(Index)== EParameterType::Color );

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= (int32)Values.Num()
             ||
             GetType(Index) != EParameterType::Color )
        {
            return;
        }

        Values[Index].Set<FParamColorType>(InValue);
    }


	TSoftObjectPtr<UObject> FParameters::GetSoftObjectValue(int32 Index) const
	{
		check(Index >= 0 && Index < (int32)Values.Num());
		check(IsSoftObjectParameterType(GetType(Index)));

		// Early out in case of invalid parameters
		if (Index < 0
			||
			Index >= (int32)Values.Num()
			||
			!IsSoftObjectParameterType(GetType(Index)))
		{
			return {};
		}

		return Values[Index].Get<FParamSoftObjectType>();
	}


	void FParameters::SetSoftObjectValue(int32 Index, const TSoftObjectPtr<UObject>& Value)
	{
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

		check(Index >= 0 && Index < (int32)Values.Num());
		check(IsSoftObjectParameterType(GetType(Index)));

		// Early out in case of invalid parameters
		if (Index < 0
			||
			Index >= (int32)Values.Num()
			||
			!IsSoftObjectParameterType(GetType(Index)))
		{
			return;
		}

		Values[Index].Set<FParamSoftObjectType>(Value);
	}


    void FParameters::GetStringValue( int32 Index, FString& OutValue ) const
    {
        check( Index >= 0 && Index < (int32)Values.Num() );
        check( GetType( Index ) == EParameterType::String );

        // Early out in case of invalid parameters
        if ( Index < 0 || Index >= (int32)Values.Num() ||
             GetType( Index ) != EParameterType::String )
        {
            OutValue = TEXT("");
			return;
        }

		OutValue = Values[Index].Get<FParamStringType>();
    }


    void FParameters::SetStringValue( int32 Index, const FString& Value )
    {
		LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

        check( Index >= 0 && Index < (int32)Values.Num() );
        check( GetType( Index ) == EParameterType::String );

        // Early out in case of invalid parameters
        if ( Index < 0 || Index >= (int32)Values.Num() ||
             GetType( Index ) != EParameterType::String )
        {
            return;
        }

        Values[Index].Set<FParamStringType>(Value);
    }

    void FParameters::GetMatrixValue(int32 Index, FMatrix44f& OutValue) const
    {
    	check( Index >= 0 && Index < (int32)Values.Num() );
    	check( GetType( Index ) == EParameterType::Matrix );

    	// Early out in case of invalid parameters
    	if ( Index < 0 || Index >= (int32)Values.Num() ||
			 GetType( Index ) != EParameterType::Matrix )
    	{
    		OutValue = FMatrix44f::Identity;
    		return;
    	}

    	OutValue = Values[Index].Get<FParamMatrixType>();
    }

    void FParameters::SetMatrixValue(int32 Index, const FMatrix44f& Value)
    {
    	LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

    	check( Index >= 0 && Index < (int32)Values.Num() );
    	check( GetType( Index ) == EParameterType::Matrix );

    	// Early out in case of invalid parameters
    	if ( Index < 0 || Index >= (int32)Values.Num() ||
			 GetType( Index ) != EParameterType::Matrix )
    	{
    		return;
    	}

    	Values[Index].Set<FParamMatrixType>(Value);
    }


	TManagedPtr<const FInstancedStruct> FParameters::GetInstancedStructValue(int32 Index) const
	{
    	check(Index >= 0 && Index < (int32)Values.Num());
    	check(GetType(Index) == EParameterType::InstancedStruct);

    	// Early out in case of invalid parameters
    	if (Index < 0 || Index >= (int32)Values.Num() ||
			GetType(Index) != EParameterType::InstancedStruct)
    	{
    		return {};
    	}

    	return Values[Index].Get<FParamInstancedStructType>();
	}


	void FParameters::SetInstancedStructValue(int32 Index, const TManagedPtr<const FInstancedStruct>& Value)
	{
    	LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

    	check(Index >= 0 && Index < (int32)Values.Num());
    	check(GetType(Index) == EParameterType::InstancedStruct);

    	// Early out in case of invalid parameters
    	if (Index < 0 || Index >= (int32)Values.Num() ||
			GetType(Index) != EParameterType::InstancedStruct)
    	{
    		return;
    	}

    	Values[Index].Set<FParamInstancedStructType>(Value);
	}

	void FParameters::GetPrimitiveValue(int32 Index, FPrimitiveExpr& OutValue) const
	{
    	check(Index >= 0 && Index < (int32)Values.Num());
    	check(GetType(Index) == EParameterType::Primitive);

    	// Early out in case of invalid parameters
    	if (Index < 0 || Index >= (int32)Values.Num() || GetType(Index) != EParameterType::Primitive)
    	{
    		return;
    	}

    	OutValue = Values[Index].Get<FParamPrimitiveType>().Get();
	}

	void FParameters::SetPrimitiveValue(int32 Index, const FPrimitiveExpr& Value)
	{
    	LLM_SCOPE_BYNAME(TEXT("MutableRuntime"));

    	check(Index >= 0 && Index < (int32)Values.Num());
    	check(GetType(Index) == EParameterType::Primitive);

    	// Early out in case of invalid parameters
    	if (Index < 0 || Index >= (int32)Values.Num() || GetType(Index) != EParameterType::Primitive)
    	{
    		return;
    	}

    	Values[Index].Set<FParamPrimitiveType>(Value);
	}

	FProjector FParameters::GetProjectorValue( int32 Index ) const
    {
        const FProgram& Program = Model->GetProgram();

        // Early out in case of invalid parameters
        if ( Index < 0
             ||
             Index >= Values.Num()
			 ||
			 Index >= Program.Parameters.Num()
             ||
             Program.Parameters[Index].Type != EParameterType::Projector )
        {
			check(false);
            return FProjector();
        }

		return Values[Index].Get<FParamProjectorType>();
    }

	void FParameters::GetProjectorValue( int32 ParameterIndex,
		EProjectorType* OutType,
		FVector3f* OutPos,
		FVector3f* OutDir,
		FVector3f* OutUp,
		FVector3f* OutScale,
		float* OutProjectionAngle ) const
	{
		check(ParameterIndex >=0 && ParameterIndex <Values.Num() );
		check( GetType(ParameterIndex)== EParameterType::Projector );

        // Early out in case of invalid parameters
        if (ParameterIndex < 0
             ||
			ParameterIndex >= Values.Num()
             ||
             GetType(ParameterIndex) != EParameterType::Projector )
        {
            return;
        }

        FProjector result = GetProjectorValue(ParameterIndex);

        // Copy results
        if (OutType) *OutType = result.type;

        if (OutPos) *OutPos = result.position;
        if (OutDir) *OutDir = result.direction;
        if (OutUp) *OutUp = result.up;
        if (OutScale) *OutScale = result.scale;

        if (OutProjectionAngle) *OutProjectionAngle = result.projectionAngle;
    }


	void FParameters::SetProjectorValue( int32 ParameterIndex,
		const FVector3f& Pos,
		const FVector3f& dir,
		const FVector3f& up,
		const FVector3f& scale,
        float projectionAngle )
	{
		check(ParameterIndex >=0 && ParameterIndex <Values.Num() );
		check( GetType(ParameterIndex)== EParameterType::Projector );

        // Early out in case of invalid parameters
        if (ParameterIndex < 0
             ||
			ParameterIndex >= Values.Num()
             ||
             GetType(ParameterIndex) != EParameterType::Projector )
        {
            return;
        }

	    // FParameters cannot change the projector type anymore
		FProjector Value;
        Value.type = EProjectorType::Count;
        if (Model)
        {
            const FProgram& Program = Model->GetProgram();
            const FProjector& Projector = Program.Parameters[ParameterIndex].DefaultValue.Get<FParamProjectorType>();
            Value.type = Projector.type;
        }

        Value.position = Pos;
        Value.direction = dir;
        Value.up = up;
        Value.scale = scale;

        Value.projectionAngle = projectionAngle;

        Values[ParameterIndex].Set<FParamProjectorType>(Value);
    }


    bool FParameters::HasSameValue( int32 thisParamIndex,
                                   const TSharedPtr<const FParameters>& other,
                                   int32 otherParamIndex ) const
    {
        if ( GetType(thisParamIndex) != other->GetType(otherParamIndex) )
        {
            return false;
        }

        return Values[thisParamIndex]==other->Values[otherParamIndex];
    }
}
