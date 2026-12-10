// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"
#include "DatasmithFacadeMaterial.h"

#include "CoreMinimal.h"

class IDatasmithExpressionInput;
class IDatasmithExpressionParameter;
class FDatasmithFacadeKeyValueProperty;
class IDatasmithMaterialExpression;
class IDatasmithUEPbrMaterialElement;

class FDatasmithFacadeMaterialExpression;

class FDatasmithFacadeExpressionInput
{
public:
	DATASMITHFACADE_API const TCHAR* GetName() const;
	DATASMITHFACADE_API void SetName(const TCHAR* InName);

	/** Returns a new FDatasmithFacadeMaterialExpression pointing to the connected expression, the returned value must be deleted after used, can be nullptr. */
	DATASMITHFACADE_API FDatasmithFacadeMaterialExpression* GetNewFacadeExpression();
	DATASMITHFACADE_API void SetExpression( FDatasmithFacadeMaterialExpression* InExpression );

	DATASMITHFACADE_API int32 GetOutputIndex() const;
	DATASMITHFACADE_API void SetOutputIndex( int32 InOutputIndex );

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeExpressionInput( IDatasmithExpressionInput* InExpressionInput, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: InternalExpressionInput(InExpressionInput)
		, ReferencedMaterial(InMaterialElement)
	{}

	IDatasmithExpressionInput& GetExpressionInput() { return *InternalExpressionInput; }
	const IDatasmithExpressionInput& GetExpressionInput() const { return *InternalExpressionInput; }

private:

	IDatasmithExpressionInput* InternalExpressionInput;

	//We hold a shared pointer to the material to make sure it stays valid while a facade objects points to it.
	TSharedPtr<IDatasmithUEPbrMaterialElement> ReferencedMaterial;
};

enum class EDatasmithFacadeMaterialExpressionType : uint64
{
	ConstantBool,
	ConstantColor,
	ConstantScalar,
	FlattenNormal,
	FunctionCall,
	Generic,
	Texture,
	TextureCoordinate,
	None = 255,
};

// not trivial to reuse EDatasmithMaterialExpressionType (eg with a "using" declaration). #swig
#define DS_CHECK_ENUM_MISMATCH(name) static_assert((uint64)EDatasmithFacadeMaterialExpressionType::name == (uint64)EDatasmithMaterialExpressionType::name, "enum mismatch");
DS_CHECK_ENUM_MISMATCH(None)
DS_CHECK_ENUM_MISMATCH(ConstantBool)
DS_CHECK_ENUM_MISMATCH(ConstantColor)
DS_CHECK_ENUM_MISMATCH(ConstantScalar)
DS_CHECK_ENUM_MISMATCH(FlattenNormal)
DS_CHECK_ENUM_MISMATCH(FunctionCall)
DS_CHECK_ENUM_MISMATCH(Generic)
DS_CHECK_ENUM_MISMATCH(Texture)
DS_CHECK_ENUM_MISMATCH(TextureCoordinate)
#undef DS_CHECK_ENUM_MISMATCH

class FDatasmithFacadeMaterialExpression
{
public:

	/** The name of the expression. Used as parameter name for material instances. */
	DATASMITHFACADE_API const TCHAR* GetName() const;
	DATASMITHFACADE_API void SetName( const TCHAR* InName );

	DATASMITHFACADE_API EDatasmithFacadeMaterialExpressionType GetExpressionType() const;

	/** Connects the default output to an expression input */
	DATASMITHFACADE_API void ConnectExpression( FDatasmithFacadeExpressionInput& ExpressionInput );

	/** Connects a specific output to an expression input */
	DATASMITHFACADE_API void ConnectExpression( FDatasmithFacadeExpressionInput& ExpressionInput, int32 OutputIndex );

	DATASMITHFACADE_API int32 GetInputCount() const;
	/**
	 * Returns a pointer to a new FDatasmithFacadeExpressionInput object wrapping the IDatasmithExpressionInput at the specified index if it exists.
	 * Returns null if the index is invalid.
	 * The caller is responsible for the destruction of returned object.
	 */
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput* GetNewFacadeInput( int32 Index );

	/** The output index to use by default for this expression when connecting it to other inputs. */
	DATASMITHFACADE_API int32 GetDefaultOutputIndex() const;
	DATASMITHFACADE_API void SetDefaultOutputIndex( int32 OutputIndex );

	virtual ~FDatasmithFacadeMaterialExpression() = default;

	void ResetExpression() { GetMaterialExpression()->ResetExpression(); }

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpression( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: InternalMaterialExpression( InMaterialExpression )
		, ReferencedMaterial( InMaterialElement )
	{}

	IDatasmithMaterialExpression* GetMaterialExpression() { return InternalMaterialExpression; }
	const IDatasmithMaterialExpression* GetMaterialExpression() const { return InternalMaterialExpression; }

	IDatasmithMaterialExpression* InternalMaterialExpression;

	//We hold a shared pointer to the material to make sure it stays valid while a facade objects points to it.
	TSharedPtr<IDatasmithUEPbrMaterialElement> ReferencedMaterial;
};

/**
 * Facade representation of Abstract class IDatasmithExpressionParameter
 */
class FDatasmithFacadeExpressionParameter
{
public:
	virtual ~FDatasmithFacadeExpressionParameter() = default;

	virtual const TCHAR* GetGroupName() const = 0;
	virtual void SetGroupName( const TCHAR* InGroupName ) = 0;
};

/**
 * Represents a UMaterialExpressionStaticBoolParameter
 */
class FDatasmithFacadeMaterialExpressionBool : public FDatasmithFacadeMaterialExpression, public FDatasmithFacadeExpressionParameter
{
public:
	bool GetBool() const;
	void SetBool(bool InValue);

	virtual const TCHAR* GetGroupName() const override;
	virtual void SetGroupName( const TCHAR* InGroupName ) override;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionBool( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionColor : public FDatasmithFacadeMaterialExpression, public FDatasmithFacadeExpressionParameter
{
public:
	/**
	 * Get the color value of the expression in a sRGB format
	 */
	void GetsRGBColor( uint8& OutR, uint8& OutG, uint8& OutB, uint8& OutA ) const;
	/**
	 * Set the color value of the expression in a sRGB format
	 */
	void SetsRGBColor( uint8 R, uint8 G, uint8 B, uint8 A );

	/**
	 * Get the color value of the expression in a linear format with values between 0 and 1.
	 */
	void GetColor( float& OutR, float& OutG, float& OutB, float& OutA ) const;
	/**
	 * Set the color value of the expression in a linear format with values between 0 and 1.
	 */
	void SetColor( float R, float G, float B, float A );

	virtual const TCHAR* GetGroupName() const override;
	virtual void SetGroupName( const TCHAR* InGroupName ) override;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionColor( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionScalar : public FDatasmithFacadeMaterialExpression, public FDatasmithFacadeExpressionParameter
{
public:
	float GetScalar() const;
	void SetScalar( float InScalar );

	virtual const TCHAR* GetGroupName() const override;
	virtual void SetGroupName( const TCHAR* InGroupName ) override;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionScalar( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionTexture : public FDatasmithFacadeMaterialExpression, public FDatasmithFacadeExpressionParameter
{
public:
	const TCHAR* GetTexturePathName() const;
	void SetTexturePathName( const TCHAR* InTexturePathName );

	/**
	 * Inputs
	 */
	FDatasmithFacadeExpressionInput GetInputCoordinate();

	/**
	 * Outputs:
	 * - RGB
	 * - R
	 * - G
	 * - B
	 * - A
	 */

	virtual const TCHAR* GetGroupName() const override;
	virtual void SetGroupName( const TCHAR* InGroupName ) override;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionTexture( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionTextureCoordinate : public FDatasmithFacadeMaterialExpression
{
public:
	int32 GetCoordinateIndex() const;
	void SetCoordinateIndex( int32 InCoordinateIndex );

	float GetUTiling() const;
	void SetUTiling( float InUTiling );

	float GetVTiling() const;
	void SetVTiling( float InVTiling );

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionTextureCoordinate( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionFlattenNormal : public FDatasmithFacadeMaterialExpression
{
public:
	/**
	 * Inputs
	 */
	FDatasmithFacadeExpressionInput GetNormal() const;

	FDatasmithFacadeExpressionInput GetFlatness() const;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionFlattenNormal( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionGeneric : public FDatasmithFacadeMaterialExpression
{
public:
	void SetExpressionName( const TCHAR* InExpressionName );
	const TCHAR* GetExpressionName() const;

	/** Get the total amount of properties in this expression */
	int32 GetPropertiesCount() const;

	/** Add a property to this expression*/
	void AddProperty( const FDatasmithFacadeKeyValueProperty* InPropertyPtr );

	/** Returns a new FDatasmithFacadeKeyValueProperty pointing to the property at the given index, the returned value must be deleted after used, can be nullptr. */
	FDatasmithFacadeKeyValueProperty* GetNewProperty( int32 Index );

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionGeneric( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};

class FDatasmithFacadeMaterialExpressionFunctionCall : public FDatasmithFacadeMaterialExpression
{
public:
	void SetFunctionPathName( const TCHAR* InFunctionPathName );
	const TCHAR* GetFunctionPathName() const;

#ifdef SWIG_FACADE
protected:
#endif
	FDatasmithFacadeMaterialExpressionFunctionCall( IDatasmithMaterialExpression* InMaterialExpression, const TSharedPtr<IDatasmithUEPbrMaterialElement>& InMaterialElement )
		: FDatasmithFacadeMaterialExpression( InMaterialExpression, InMaterialElement )
	{}
};


class FDatasmithFacadeUEPbrMaterial :
	public FDatasmithFacadeBaseMaterial
{
	friend class FDatasmithFacadeScene;

public:
	DATASMITHFACADE_API FDatasmithFacadeUEPbrMaterial( const TCHAR* InElementName );

	virtual ~FDatasmithFacadeUEPbrMaterial() {}

	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetBaseColor() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetMetallic() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetSpecular() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetRoughness() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetEmissiveColor() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetOpacity() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetNormal() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetRefraction() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetAmbientOcclusion() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetClearCoat() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetClearCoatRoughness() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetWorldPositionOffset() const;
	DATASMITHFACADE_API FDatasmithFacadeExpressionInput GetMaterialAttributes() const;

	DATASMITHFACADE_API int GetBlendMode() const;
	DATASMITHFACADE_API void SetBlendMode( int bInBlendMode );

	DATASMITHFACADE_API bool GetTwoSided() const;
	DATASMITHFACADE_API void SetTwoSided( bool bTwoSided );

	DATASMITHFACADE_API bool GetUseMaterialAttributes() const;
	DATASMITHFACADE_API void SetUseMaterialAttributes( bool bInUseMaterialAttributes );

	/** If a material is only referenced by other materials then it is only used as a material function and there is no need to instantiate it. */
	DATASMITHFACADE_API bool GetMaterialFunctionOnly() const;
	DATASMITHFACADE_API void SetMaterialFunctionOnly(bool bInMaterialFunctionOnly);

	DATASMITHFACADE_API float GetOpacityMaskClipValue() const;
	DATASMITHFACADE_API void SetOpacityMaskClipValue(float InClipValue);

	DATASMITHFACADE_API int32 GetExpressionsCount() const;

	/** Returns a new FDatasmithFacadeMaterialExpression pointing to the expression at the given index, the returned value must be deleted after used, can be nullptr. */
	DATASMITHFACADE_API FDatasmithFacadeMaterialExpression* GetNewFacadeExpression( int32 Index );

	DATASMITHFACADE_API int32 GetExpressionIndex( const FDatasmithFacadeMaterialExpression& Expression ) const;

	template< typename T >
	T AddMaterialExpression()
	{
	}

	/** Reset all expression to their default values and remove all connections */
	void ResetExpressionGraph()
	{
		constexpr bool bRemoveAllExpressions = false;
		GetDatasmithUEPbrMaterialElement()->ResetExpressionGraph( bRemoveAllExpressions );
	}

	/** If a parent material is generated from this material, this will be its label. If none, the instance and the parent will have the same label. */
	DATASMITHFACADE_API void SetParentLabel( const TCHAR* InParentLabel );
	DATASMITHFACADE_API const TCHAR* GetParentLabel() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeUEPbrMaterial( const TSharedRef<IDatasmithUEPbrMaterialElement>& InMaterialRef );

	DATASMITHFACADE_API IDatasmithMaterialExpression* AddMaterialExpression( const EDatasmithFacadeMaterialExpressionType ExpressionType );

	DATASMITHFACADE_API TSharedRef<IDatasmithUEPbrMaterialElement> GetDatasmithUEPbrMaterialElement() const;
};

template<>
inline FDatasmithFacadeMaterialExpressionBool FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionBool >()
{
	return FDatasmithFacadeMaterialExpressionBool( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::ConstantBool), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionColor FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionColor >()
{
	return FDatasmithFacadeMaterialExpressionColor( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::ConstantColor ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionFlattenNormal FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionFlattenNormal >()
{
	return FDatasmithFacadeMaterialExpressionFlattenNormal( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::FlattenNormal ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionFunctionCall FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionFunctionCall >()
{
	return FDatasmithFacadeMaterialExpressionFunctionCall( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::FunctionCall ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionGeneric FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionGeneric >()
{
	return FDatasmithFacadeMaterialExpressionGeneric( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::Generic ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionScalar FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionScalar >()
{
	return FDatasmithFacadeMaterialExpressionScalar( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::ConstantScalar ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionTexture FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionTexture >()
{
	return FDatasmithFacadeMaterialExpressionTexture( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::Texture ), GetDatasmithUEPbrMaterialElement() );
}

template<>
inline FDatasmithFacadeMaterialExpressionTextureCoordinate FDatasmithFacadeUEPbrMaterial::AddMaterialExpression< FDatasmithFacadeMaterialExpressionTextureCoordinate >()
{
	return FDatasmithFacadeMaterialExpressionTextureCoordinate( AddMaterialExpression( EDatasmithFacadeMaterialExpressionType::TextureCoordinate ), GetDatasmithUEPbrMaterialElement() );
}
