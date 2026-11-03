// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FEngineVersion;

/**
 * Which engine build this plugin says it is, asked in one place so that a test can answer differently.
 *
 * Everything that records or states a build goes through here rather than calling FEngineVersion::Current itself.
 * @see TestInterface::OverrideTestEngineVersion, which is the only thing that makes the answer anything else.
 */
namespace UE::ProvenanceC2PA::EngineVersionUtils
{
/** @return The build this is, which a test may have been told to answer differently. */
const FEngineVersion& GetEngineVersion();
}
