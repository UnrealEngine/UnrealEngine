// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"
#include "DataTypes/PVGrowerParams.h"
#include "Serialization/ArchiveCrc32.h"
#include "Data/Registry/PCGDataType.h"
#include "PVGrowerSettingsData.generated.h"

#define PV_GROWER_SETTINGS_OVERRIDE_CRC(Params)\
virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override\
{\
	Super::AddToCrc(Ar, bFullDataCrc); \
	if (bFullDataCrc)\
	{\
		FString ClassName = StaticClass()->GetPathName();\
		Ar << ClassName;\
		Ar << Params;\
	}\
	else\
	{\
		AddUIDToCrc(Ar);\
	}\
}\

USTRUCT()
struct FPVDataTypeInfoGrowerPhyllotaxy : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerPhyllotaxyData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVGrowerPhyllotaxyWithTargets ParamsWithTargets;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerPhyllotaxy)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(ParamsWithTargets);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerAxial : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerAxialData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVAxialParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerAxial)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerLateral : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerLateralData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVLateralParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerLateral)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerAgeSenescence : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerAgeSenescenceData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVAgeSenescenceParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerAgeSenescence)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerRandomAngle : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerRandomAngleData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVGrowerRandomAngleWithTargets ParamsWithTargets;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerRandomAngle)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(ParamsWithTargets);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerBranching : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerBranchingData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVGrowerBranchingWithTargets ParamsWithTargets;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerBranching)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(ParamsWithTargets);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerGravity : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerGravityData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVGrowerGravityParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerGravity)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerLeafGrowth : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerLeafGrowthData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVLeafGrowthParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerLeafGrowth)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerPhototropism : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerPhototropismData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVGrowerPhototropismWithTargets ParamsWithTargets;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerPhototropism)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(ParamsWithTargets);
	//~ End UPCGData interface
};

USTRUCT()
struct FPVDataTypeInfoGrowerTrunkGrowth : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerTrunkGrowthData : public UPCGData
{
	GENERATED_BODY()

public:
	FPVTrunkGrowthParams Params;
	
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrowerTrunkGrowth)
	PV_GROWER_SETTINGS_OVERRIDE_CRC(Params);
	//~ End UPCGData interface
};