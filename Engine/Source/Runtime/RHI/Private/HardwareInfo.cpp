// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


/*=============================================================================
	HardwareInfo.cpp: Implements the FHardwareInfo class
=============================================================================*/


#include "HardwareInfo.h"
#include "RHIGlobals.h"


RHI_API const FName NAME_RHI( "RHI" );
RHI_API const FName NAME_TextureFormat( "TextureFormat" );
RHI_API const FName NAME_DeviceType( "DeviceType" );

void FHardwareInfo::RegisterHardwareInfo( const FName SpecIdentifier, const FString& HardwareInfo )
{
	// Ensure we are adding a valid identifier to the map
	check(	SpecIdentifier == NAME_RHI || 
			SpecIdentifier == NAME_TextureFormat ||
			SpecIdentifier == NAME_DeviceType );

	GRHIGlobals.HardwareInfo.Add( SpecIdentifier, HardwareInfo );
}

FString FHardwareInfo::GetHardwareInfo(const FName SpecIdentifier)
{
	return GRHIGlobals.HardwareInfo.FindRef(SpecIdentifier);
}

const FString FHardwareInfo::GetHardwareDetailsString()
{
	FString DetailsString;

	int32 DetailsAdded = 0;

	for( TMap< FName, FString >::TConstIterator SpecIt( GRHIGlobals.HardwareInfo ); SpecIt; ++SpecIt )
	{
		// Separate all entries with a comma
		if( DetailsAdded++ > 0 )
		{
			DetailsString += TEXT( ", " );
		}

		FString SpecID = SpecIt.Key().ToString();
		FString SpecValue = SpecIt.Value();
		
		DetailsString += ( ( SpecID + TEXT( "=" ) ) + SpecValue );
	}
	return DetailsString;
}
