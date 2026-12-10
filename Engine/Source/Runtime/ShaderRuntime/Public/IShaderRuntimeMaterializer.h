// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

struct FShaderRuntimeCanonicalTable
{
	virtual ~FShaderRuntimeCanonicalTable() = default;
};

struct FShaderRuntimeMaterializationInfo
{
	/** Frequency of the shader */
	EShaderFrequency Frequency = SF_NumBits;
	
	/** If true, source scanning assumes byte aligned records */
	bool bSourceByteAlignedRecords = false;
	
	/** If true, produces byte aligned records */
	bool bDestByteAlignedRecords = false;
	
	/** Should the resulting shader be signed? */
	bool bSign = true;
};

struct FShaderRuntimeGroupShader
{
	/** Shader byte code */
	TConstArrayView<uint8> ShaderCode;

	/** Frequency of the shader */
	EShaderFrequency Frequency = SF_NumBits;
};

class FShaderColumnWriter;
struct FShaderColumnCursors;
struct FShaderColumnGroupState;

class IShaderRuntimeMaterializer
{
public:
	virtual ~IShaderRuntimeMaterializer() = default;

	/**
	 * Create a new canonical table, canonical tables store common-form identities discovered through dematerialization
	 */
	virtual FShaderRuntimeCanonicalTable* CreateCanonicalTable() = 0;

	/**
	 * Dematerialize a shader, this removes common-form identities through the given canonical table
	 * @param ShaderCode Shader to be de-materialized
	 * @param Table Table to de-materialize against, may be committed
	 * @param Info General materialization info
	 * @param Out Destination byte-code
	 * @return Success code
	 */
	virtual bool Dematerialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) = 0;

	/**
	 * Materialize a shader, this reconstructs common-form identities through the given canonical table
	 * @param ShaderCode Shader to be materialized
	 * @param Table Table to de-materialize against, may be committed
	 * @param Info General materialization info
	 * @param Out Destination byte-code
	 * @return Success code
	 */
	virtual bool Materialize(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) = 0;

	/** Lay one clustered shader out into the column writer */
	virtual bool LayoutColumnShader(const FShaderRuntimeGroupShader& Shader, const FShaderRuntimeMaterializationInfo& Info, FShaderColumnWriter& Writer) = 0;

	/** Advance every column cursor past one shader */
	virtual bool SkipColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State) = 0;

	/** Materialize the shader the column cursors stand at */
	virtual bool BuildColumnShader(FShaderColumnCursors& Cursors, FShaderColumnGroupState& State, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) = 0;

	/**
	 * Precompute the container hash, if any
	 * @param ShaderCode Read-write shader to compute hash for
	 * @param Table Must match runtime canonical table
	 * @param Info Must match runtime materialization info
	 * @return success state
	 */
	virtual bool PrecomputeContainerHash(TArrayView<uint8> ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info) = 0;

	/**
	 * Survey the instruction shapes of a shader, the shader is de-materialized against the committed table first
	 * @param ShaderCode Shader to be surveyed
	 * @param CommittedTable Committed table the shapes are hashed against
	 * @param WorkerTable Uncommitted table receiving the census
	 * @param Info General materialization info
	 * @return Success code
	 */
	virtual bool SurveyShapes(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* CommittedTable, FShaderRuntimeCanonicalTable* WorkerTable, const FShaderRuntimeMaterializationInfo& Info) = 0;

	/**
	 * Check if a table carries a committed shape section
	 * @param Table Table to check, may be committed
	 * @return True if clustering can run against the table
	 */
	virtual bool HasShapeTable(FShaderRuntimeCanonicalTable* Table) = 0;

	/**
	 * Cluster a de-materialized shader, this replaces function block instructions with shape references from the committed table
	 * @param ShaderCode De-materialized shader to be clustered
	 * @param Table Committed table carrying the shape section
	 * @param Info General materialization info
	 * @param Out Destination byte-code
	 * @return Success code, the shader is left as it is on failure
	 */
	virtual bool Cluster(const TConstArrayView<uint8>& ShaderCode, FShaderRuntimeCanonicalTable* Table, const FShaderRuntimeMaterializationInfo& Info, TArray<uint8>& Out) = 0;

	/**
	 * Merge a set of canonical tables, merging occurs through canonical identities
	 */
	virtual void Merge(FShaderRuntimeCanonicalTable* Dest, TConstArrayView<FShaderRuntimeCanonicalTable*> Tables) = 0;

	/**
	 * Prune a canonical table against the respective budget
	 */
	virtual void Prune(FShaderRuntimeCanonicalTable* Dest, FShaderRuntimeCanonicalTable* Source) = 0;

	/**
	 * Commit a canonical table, this basically freezes its contents,
	 * successive materialization will not insert new canonicals.
	 */
	virtual void Commit(FShaderRuntimeCanonicalTable* Table) = 0;

	/**
	 * Destroy a canonical table
	 */
	virtual void Discard(FShaderRuntimeCanonicalTable* Table) = 0;

	/**
	 * Serialize a canonical table
	 * @param Ar Destination archive
	 */
	virtual void Serialize(FShaderRuntimeCanonicalTable* Table, FArchive& Ar) = 0;

	/**
	 * Repopulate the dematerialization lookup tree, required after deserialization.
	 */
	virtual void BuildDematerializationTree(FShaderRuntimeCanonicalTable* Table) = 0;

	/**
	 * Dump a canonical table to log
	 * @param Table Table to dump
	 * @param bVerbose If true, performs a detailed dump of table contents
	 */
	virtual void Dump(FShaderRuntimeCanonicalTable* Table, bool bVerbose) = 0;

	/**
	 * Dump all canonical tables to log
	 * @param bVerbose If true, performs a detailed dump of table contents
	 */
	virtual void Dump(bool bVerbose) = 0;

	/**
	 * Clear any internal state
	 */
	virtual void Clear() = 0;
};
