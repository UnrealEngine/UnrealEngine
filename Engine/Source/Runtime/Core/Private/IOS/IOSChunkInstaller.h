// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <Foundation/NSBundle.h>
#include "GenericPlatform/GenericPlatformChunkInstall.h"
#include "Containers/Map.h"

struct FIOSChunkStatus
{
    NSBundleResourceRequest* Request;
};

/**
 * IOS implementation of FGenericPlatformChunkInstall.
 */
class FIOSChunkInstall : public FGenericPlatformChunkInstall
{
public:
    
    CORE_API FIOSChunkInstall();
    CORE_API virtual ~FIOSChunkInstall();
    
    /**
     * Check if a given reporting type is supported.
     *
     * @param ReportType Enum specifying how progress is reported.
     * @return true if reporting type is supported on the current platform.
     */
    CORE_API virtual bool GetProgressReportingTypeSupported(EChunkProgressReportingType::Type ReportType) override;
    
    /**
     * Get the current install progress of a chunk.  Let the user specify report type for platforms that support more than one.
     *
     * @param ChunkID The id of the chunk to check.
     * @param ReportType The type of progress report you want.
     * @return A value whose meaning is dependent on the ReportType param.
     */
    CORE_API virtual float GetChunkProgress( uint32 ChunkID, EChunkProgressReportingType::Type ReportType ) override;
    
    /**
     * Inquire about the priority of chunk installation vs. game IO.
     *
     * @return Paused, low or high priority.
     */
    CORE_API virtual EChunkInstallSpeed::Type GetInstallSpeed() override;
    
    /**
     * Specify the priority of chunk installation vs. game IO.
     *
     * @param InstallSpeed Pause, low or high priority.
     * @return false if the operation is not allowed, otherwise true.
     */
    CORE_API virtual bool SetInstallSpeed( EChunkInstallSpeed::Type InstallSpeed ) override;
    
    /**
     * Hint to the installer that we would like to prioritize a specific chunk
     *
     * @param ChunkID The id of the chunk to prioritize.
     * @param Priority The priority for the chunk.
     * @return false if the operation is not allowed or the chunk doesn't exist, otherwise true.
     */
    CORE_API virtual bool PrioritizeChunk( uint32 ChunkID, EChunkPriority::Type Priority ) override;
    
    /**
     * Debug function to start transfer of next chunk in the transfer list.  When in PlayGo HostFS emulation, this is the only
     * way moving out of network-local will happen for a chunk.	 Does nothing in a shipping build.
     *
     * @return true if the operation succeeds.
     */
    CORE_API virtual bool DebugStartNextChunk( ) override;

private:

	/**
	 * Get the current location of a chunk.
	 *
	 * @param ChunkID The id of the chunk to check.
	 * @return Enum specifying whether the chunk is available to use, waiting to install, or does not exist.
	 */
	virtual EChunkLocation::Type GetChunkLocation(uint32 ChunkID) override;
    
    /**
     * Get the current location of a chunk.
     *
     * @param ChunkID The id of the chunk to check.
     * @return Enum specifying whether the chunk is available to use, waiting to install, or does not exist.
     */
    virtual EChunkLocation::Type GetChunkLocation( uint32 ChunkID, bool bSkipMount );
    
    /**
     * Get the current percent downloaded of a chunk.
     *
     * @param ChunkID The id of the chunk to check.
     * @return Percent downloaded in 99.99 format.
     */
    float GetChunkPercentComplete(uint32 ChunkID);
    
    /** Unload PlayGo and free everything up */
    void ShutDown();
    
private:
    
    /** map of chunk IDs to the cached status of that chunk */
    TMap<uint32, FIOSChunkStatus> ChunkStatus;
    TSet<int32> MountedChunks;
};
