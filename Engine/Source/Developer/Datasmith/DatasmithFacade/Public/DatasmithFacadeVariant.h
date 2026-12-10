// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"
#include "DatasmithFacadeActor.h"

// Datasmith SDK classes.
class IDatasmithBasePropertyCaptureElement;
class IDatasmithActorBindingElement;
class IDatasmithVariantElement;
class IDatasmithVariantSetElement;
class IDatasmithLevelVariantSetsElement;

// Datasmith facade classes.
class FDatasmithFacadeBaseMaterial;

enum class EDatasmithFacadePropertyCategory : uint64
{
	Undefined = 0,
	Generic = 1,
	RelativeLocation = 2,
	RelativeRotation = 4,
	RelativeScale3D = 8,
	Visibility = 16,
	Material = 32,
	Color = 64,
	Option = 128
};

// not trivial to reuse EDatasmithMaterialExpressionType (eg with a "using" declaration). #swig
#define DS_CHECK_ENUM_MISMATCH(name) static_assert((uint64)EDatasmithFacadePropertyCategory::name == (uint64)EDatasmithPropertyCategory::name, "enum mismatch");
DS_CHECK_ENUM_MISMATCH(Undefined)
DS_CHECK_ENUM_MISMATCH(Generic)
DS_CHECK_ENUM_MISMATCH(RelativeLocation)
DS_CHECK_ENUM_MISMATCH(RelativeRotation)
DS_CHECK_ENUM_MISMATCH(RelativeScale3D)
DS_CHECK_ENUM_MISMATCH(Visibility)
DS_CHECK_ENUM_MISMATCH(Material)
DS_CHECK_ENUM_MISMATCH(Color)
DS_CHECK_ENUM_MISMATCH(Option)
#undef DS_CHECK_ENUM_MISMATCH

class FDatasmithFacadePropertyCapture :
	public FDatasmithFacadeElement
{
public:

	DATASMITHFACADE_API FDatasmithFacadePropertyCapture();

	virtual ~FDatasmithFacadePropertyCapture() {}

	DATASMITHFACADE_API void SetPropertyPath(const TCHAR* Path);

	DATASMITHFACADE_API const TCHAR* GetPropertyPath();

	DATASMITHFACADE_API EDatasmithFacadePropertyCategory GetCategory() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadePropertyCapture(
		const TSharedRef<IDatasmithBasePropertyCaptureElement>& InInternalPropertyCapture
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithBasePropertyCaptureElement> GetDatasmithPropertyCapture() const;
};

class FDatasmithFacadeActorBinding :
	public FDatasmithFacadeElement
{
public:

	DATASMITHFACADE_API FDatasmithFacadeActorBinding(
		FDatasmithFacadeActor* InActorPtr
	);

	virtual ~FDatasmithFacadeActorBinding() {}

	DATASMITHFACADE_API void AddPropertyCapture(
		FDatasmithFacadePropertyCapture* InPropertyCapturePtr
	);

	DATASMITHFACADE_API int32 GetPropertyCapturesCount() const;

	DATASMITHFACADE_API FDatasmithFacadePropertyCapture* GetNewPropertyCapture(
		int32 PropertyCaptureIndex
	);

	DATASMITHFACADE_API void RemovePropertyCapture(
		FDatasmithFacadePropertyCapture* InPropertyCapturePtr
	);

	DATASMITHFACADE_API void AddRelativeLocationCapture(
		double X,
		double Y,
		double Z
	);

	DATASMITHFACADE_API void AddRelativeRotationCapture(
		double Pitch,
		double Yaw,
		double Roll
	);

	DATASMITHFACADE_API void AddRelativeRotationCapture(
		double X,
		double Y,
		double Z,
		double W
	);

	DATASMITHFACADE_API void AddRelativeScaleCapture(
		double X,
		double Y,
		double Z
	);

	DATASMITHFACADE_API void AddRelativeTransformCapture(
		const double InMatrix[16],
		bool bRowMajor = false
	);

	void AddRelativeTransformCapture(
		const float InMatrix[16],
		bool bRowMajor = false
	)
	{
		double InMatrixD[16];
		for(int I = 0; I < 16; ++I)
		{
			InMatrixD[I] = InMatrix[I];
		}
		AddRelativeTransformCapture(InMatrixD, bRowMajor);
	}

	DATASMITHFACADE_API void AddVisibilityCapture(
		bool bInVisibility
	);

	DATASMITHFACADE_API void AddMaterialCapture(
		FDatasmithFacadeBaseMaterial* InMaterialPtr
	);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeActorBinding(
		const TSharedRef<IDatasmithActorBindingElement>& InInternalActorBinding
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithActorBindingElement> GetDatasmithActorBinding() const;
};

class FDatasmithFacadeVariant :
	public FDatasmithFacadeElement
{
public:

	DATASMITHFACADE_API FDatasmithFacadeVariant(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeVariant() {}

	DATASMITHFACADE_API void AddActorBinding(
		FDatasmithFacadeActorBinding* InActorBindingPtr
	);

	DATASMITHFACADE_API int32 GetActorBindingsCount() const;

	DATASMITHFACADE_API FDatasmithFacadeActorBinding* GetNewActorBinding(
		int32 ActorBindingIndex
	);

	DATASMITHFACADE_API void RemoveActorBinding(
		FDatasmithFacadeActorBinding* InActorBindingPtr
	);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeVariant(
		const TSharedRef<IDatasmithVariantElement>& InInternalVariant
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithVariantElement> GetDatasmithVariant() const;
};

class FDatasmithFacadeVariantSet :
	public FDatasmithFacadeElement
{
public:

	DATASMITHFACADE_API FDatasmithFacadeVariantSet(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeVariantSet() {}

	DATASMITHFACADE_API void AddVariant(
		FDatasmithFacadeVariant* InVariantPtr
	);

	DATASMITHFACADE_API int32 GetVariantsCount() const;

	DATASMITHFACADE_API FDatasmithFacadeVariant* GetNewVariant(
		int32 VariantIndex
	);

	DATASMITHFACADE_API void RemoveVariant(
		FDatasmithFacadeVariant* InVariantPtr
	);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeVariantSet(
		const TSharedRef<IDatasmithVariantSetElement>& InInternalVariantSet
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithVariantSetElement> GetDatasmithVariantSet() const;
};

class FDatasmithFacadeLevelVariantSets :
	public FDatasmithFacadeElement
{
public:

	DATASMITHFACADE_API FDatasmithFacadeLevelVariantSets(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeLevelVariantSets() {}

	DATASMITHFACADE_API void AddVariantSet(
		FDatasmithFacadeVariantSet* InVariantSetPtr
	);

	DATASMITHFACADE_API int32 GetVariantSetsCount() const;

	DATASMITHFACADE_API FDatasmithFacadeVariantSet* GetNewVariantSet(
		int32 VariantSetIndex
	);

	DATASMITHFACADE_API void RemoveVariantSet(
		FDatasmithFacadeVariantSet* InVariantSetPtr
	);

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeLevelVariantSets(
		const TSharedRef<IDatasmithLevelVariantSetsElement>& InInternalLevelVariantsSet
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithLevelVariantSetsElement> GetDatasmithLevelVariantSets() const;
};
