// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PippenCommon.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void* HPIPPENTHREADPACK;
typedef void* HPIPPENAPPLY;


typedef struct PippenThreadPackParameters
{
	uint8_t ReadThreads;
	uint8_t ProcessThreads;
	void* ThreadUserPtr;
} PippenThreadPackParameters;


typedef enum PippenDecryptResult
{
	// The decrypted data is valid and can be used.
	PippenDecryptResult_Success,
	// The decrypted data was corrupted or the key/tag didn't match, and can't be used.
	PippenDecryptResult_Failed,
	// The decryption provider is not available, and Pippen should use openssl internally instead.
	PippenDecryptResult_Unavailable,
} PippenDecryptResult;

typedef PippenDecryptResult (PippenExternalDecryptFn)(const uint32_t* IV /* [3] */, const uint32_t* AuthTag /* [4] */, const uint8_t* InCiphertext, uint8_t* OutCleartext, uint32_t BufferSize, void* Context);

typedef struct PippenApplyCreateParameters
{
	// Per-instance context passed as the first argument to every HAL file and log
	// function (see PippenApplySetHALFunctions).
	void* FileContextPtr;
	void* LogContextPtr;

	// Backup read support - if and when pippen encounters an unexpected issue this function will be used to request
	// the installed data. This should return the data for the target state, not the source state.
	bool (*RequestBackupReadFn)(void* ContextPtr, uint64_t ReadId, uint8_t* Destination, const char* Filename, uint64_t Offset, uint32_t Size);
	void* RequestBackupReadContextPtr;

	// External decryption support. Pippen internally uses openssl with cpu accelerated instructions and should generally be
	// fast enough, however if you have access to hardware decryption that can decrypt a GCM stream then provide this function
	// pointer. This function may be called concurrently from multiple threads depending on the ProcessThreads available.
	PippenExternalDecryptFn* ExternalDecryptFn;
	void* ExternalDecryptContextPtr;

	// If sharing threads across multiple instances of pippen, pass the thread pack here. Pippen will take
	// a reference to this so you can free it immediately after PippenApplyCreate if desired.
	HPIPPENTHREADPACK ThreadPack;

	// If ThreadPack is not passed, these options will be used to create a thread pack internally.
	PippenThreadPackParameters ThreadOptions;

	// If the patch is encrypted, this must be the same key provided to the patch generator.
	uint8_t EncryptionKey[32];

	// If resuming a patch that was completely destroyed (i.e. PippenApplyDestroy was called), this is a pointer
	// to any resume data that was captured from PippenApplySaveResumeData. This data is copied internally and can
	// be deleted after PippenApplyCreate completed.
	uint8_t* ResumeData;
	uint64_t ResumeDataSize;

	// If set, the patch payload files will get truncated as they are read, minimizing disk space usage.
	bool Truncate;

	// If set, the patch will check that the on disk data matches the final data only and any failures are
	// a backup read request. 
	bool RepairOnly;

	// If set to false, Pippen will not read data that it doesn't have to in order to apply the patch, saving some read
	// time in exchange for not validating that data on disk. This is ignored if RepairOnly is set or if it's
	// a repair only patch.
	bool ValidateUnchangedData;

	// How many whole-section backup reads Pippen will issue for a single section before it gives up
	// and fails with PippenApplyRunResult_BackupReadCorrupt. 0 is treated as 1. Default 3.
	uint32_t MaxSectionBackupReadAttempts;

	// Pippen allows multiple sections to be processing at the same time, this is the max limit.
	uint8_t MaxOutstandingSections;
} PippenApplyCreateParameters;

typedef enum PippenApplyCreateResult
{
	PippenApplyCreateResult_Success,
	/* All good. */

	PippenApplyCreateResult_OpenFailed,
	/* The metadata file couldn't be opened. */

	PippenApplyCreateResult_IOFailed,
	/* A read failed - this is likely a file corruption as the compressed sizew didn't match the size on disk. */

	PippenApplyCreateResult_DecryptionFailed,
	/* The metadata is encrypted and the given key didn't match */

	PippenApplyCreateResult_InvalidFile,
	/* One or more internal consistency checks failed */

	PippenApplyCreateResult_InvalidParameters,
	/* One of more required parameters were missing */

	PippenApplyCreateResult_InvalidResumeData,
	/* The provided resume data was corrupted or invalid */

	PippenApplyCreateResult_ThreadCreateFailed
	/* No explicit ThreadPack was supplied and a new one failed to create. */
} PippenApplyCreateResult;

uint32_t PippenApplyGetVersion(void);
/*
	Returns the version the library thinks it is. Check against PIPPEN_HEADER_LIB_VERSION to 
	ensure lib/header match.
*/


void PippenGetDefaultThreadPackParameters(PippenThreadPackParameters* OutParameters);
/*
	Initializes an options structure with sane defaults.
*/

HPIPPENTHREADPACK PippenThreadPackCreate(PippenThreadPackParameters Parameters);
/*
	Creates the given number of threads for use in applying Pippen patches. This can be reused
	across multiple pippen instances, including multiple concurrent instances - the
	threads will be shared.
*/

void PippenThreadPackDestroy(HPIPPENTHREADPACK ThreadPack);
/*
	Releases the reference on the thread pack. If an outstanding Pippen context is still using
	the thread pack it will not be deleted until the context is done with it.
*/

void PippenApplySetHALFunctions(const PippenHALFunctions* HALFunctions);
/*
	Hooks to various HAL/OS functions. All functions are required unless otherwise noted in the
	struct declaration.
*/

void PippenGetDefaultApplyCreateParameters(PippenApplyCreateParameters* OutParameters);
/*
	Initializes a parameters structure with sane defaults.
*/

PippenApplyCreateResult PippenApplyCreate(
	const char* InInstallDirectory, 
	const char* InPatchFilename, 
	const PippenApplyCreateParameters* InParameters,
	HPIPPENAPPLY* OutContext
);
/*
	Create a context for apply a pippen patch.

	This opens and sets up the context necessary for applying the patch but does not start. Encryption
	errors will happen at this point if the key is invalid.
*/

typedef enum PippenApplyRunResult
{
	PippenApplyRunResult_Success,
	/*
		The patch was applied successfully. Data files affected by this patch are verified to be in the
		"new" state.
	*/

	PippenApplyRunResult_OutOfDiskSpace,
	/*
		A write failed due to disk space issues. Once additional disk space has been cleared, call 
		PippenApplyRun again to continue application of the patch. If disk space cannot be cleared,
		destroy the context as usual.
		\todo how to return how much more space is needed?
	*/

	PippenApplyRunResult_Aborted,
	/*
		A call to PippenApplyAbort was made. Destroy as needed.
	*/

	PippenApplyRunResult_Failed_Parameters,
	/*
		Null was passed toe PippinRun
	*/

	PippenApplyRunResult_Failed_Consistency,
	/*
		While running the patch the metadata didn't match up as expected and so the patch is bad.
	*/

	PippenApplyRunResult_Failed_BackupStart,
	/*
		Backup data was needed and either there was no backup provider available or it failed
		to start the read.
	*/

	PippenApplyRunResult_Failed_BackupRead,
	/*
		Backup data was started but failure was passed in the completion callback.
	*/

	PippenApplyRunResult_Failed_Write,
	/*
		The write failed for a reason other than disk space.
	*/

	PippenApplyRunResult_Failed_Open,
	/*
		Pippen couldn't open a file to patch
	*/

	PippenApplyRunResult_BackupReadCorrupt
	/*
		A whole-section backup read completed but the section still didn't match
		the expected "new" hash, and this happened
		PippenApplyCreateParameters::MaxSectionBackupReadAttempts times for the
		same section. The backup source is treated as corrupt and the patch fails.
	*/
} PippenApplyRunResult;


PippenApplyRunResult PippenApplyRun(HPIPPENAPPLY Context);
/*
	Starts or resumes applying the patch that was created using PippenApplyCreate.

	This function does not return until the patch is complete or is aborted. It is safe
	to call this from another thread to make the operation asynchronous.
	
	\todo how to pass error details for analytics capture.

	See PippenApplyRunResult for details on return values. Note that because Pippen falls back
	to reading the installation data when things aren't expected, actually complete failure
	modes are rare - usually this manifests in a backup read failing the network fetch from
	whatever backing store is being used. 

	The most common failure more you're likely to get is a disk space issue. In this case Pippen
	returns control to the caller and "holds position" waiting for space to be made. Once completed,
	call PippenApplyRun again to continue patching. If the context is destroyed, backup reads
	are likely to be needed due to data held in memory from earlier writes. To prevent this,
	either continue the patch without destroying the context or save the data with PippenApplySaveResumeData.
*/

void PippenApplyDestroy(HPIPPENAPPLY Context);
/*
	Frees all state associated with the context. The Context is no longer valid after this call.

	This cannot be called while PippenApplyRun is running - PippenApplyAbort must be called first,
	after which PippenApplyRun will return. Only then can PippenApplyDestroy be called.
*/

void PippenApplySetPaused(HPIPPENAPPLY Context, bool Paused);
/*
	When set to true, all async operations will complete the current atomic unit of work. 
	Any created threads will remain alive, but in a waitable state. PippenApplyRun will
	stop advancing work, but will not return execution to the caller.
*/

void PippenApplyAbort(HPIPPENAPPLY Context);
/*
	When called, all async operations will complete the current atomic unit of work. 
PippenApplyRun will stop advancing work	and return execution to the caller with PippenApplyRunResult_Aborted.
*/

bool PippenApplySaveResumeData(HPIPPENAPPLY Context, uint8_t** OutResumeData, uint64_t* OutResumeDataSize);
/*
	If paused due to disk space issues this function can be used to copy out any in memory
	temporary patch data. Later this data can be provided to PippenApplyCreate to prevent backup reads
	due to lost temporary data.
*/

void PippenApplyDeleteResumeData(uint8_t* ResumeData);
/*
	Deletes data allocated by PippenApplySaveResumeData.
*/

bool PippenApplyPostBackupReadResult(HPIPPENAPPLY Context, uint64_t ReadId, bool bSucceeded);
/*
	Reports the result of a backup read that was initiated earlier via a call to the function
	pointer returned by PippenApplyCreateParameters::RequestBackupReadFn. In order to successfully
	complete patching this must be called once for every call made to PippenApplyCreateParameters::RequestBackupReadFn
	that returned true.

	It is not necessary to call this when aborting a patch (unless the patch is then resumed again).
*/

float PippenApplyGetProgress(HPIPPENAPPLY Context);
/*
	Returns the percentage progress through the patch with 1 being 100%.
*/

uint32_t PippenApplyGetFileCount(HPIPPENAPPLY Context);
/*
	Returns the total number of files that will be operated on. Note this will include files that will be
	deleted as part of the patch.
*/

const char* PippenApplyGetFileName(HPIPPENAPPLY Context, uint32_t Index);
/*
	Returns the filename of a file that Pippen will operate on. The file may be deleted.
	Index must be between 0 and PippenApplyGetFileCount. The returned name is utf8 and is constant
	and is deleted when the context is destroyed.
*/

typedef struct PippenFileMetadata
{
	const char* Filename;
	uint64_t OldFileSize;
	uint64_t NewFileSize;
	bool WillBeDeleted;
} PippenFileMetadata;
bool PippenApplyGetFileMetadata(HPIPPENAPPLY Context, uint32_t Index, PippenFileMetadata* OutMetadata);
/*
	Gets info about the files Pippen will work on. Return false with invalid parameters.
*/

uint32_t PippenApplyGetPayloadFileCount(HPIPPENAPPLY Context);
/*
	Returns the number of payload files this patch requires. Payload files are the files
	that contain "new" data not copied from the existing installation.
*/

uint64_t PippenApplyGetPayloadFileSize(HPIPPENAPPLY Context, uint32_t Index);
/*
	Returns the expected size of a required payload file prior to starting patch application.
*/

typedef struct PippenSaveDescriptorParameters
{
	// Per-instance context passed to every HAL file & log function.
	void* FileContextPtr;
	void* LogContextPtr;
	uint8_t EncryptionKey[32];
} PippenSaveDescriptorParameters;

void PippenGetDefaultSaveDescriptorParameters(PippenSaveDescriptorParameters* OutOptions);
/*
	Initializes an options structure with sane defaults.
*/

bool PippenSavePatchDescriptors(const char* InPatchFilename, const PippenSaveDescriptorParameters* InParameters, const char* InOutputDirectory);
/*
	Open the given patch file and export a single CSV file for each file in the patch detailing which bytes ranges
	are matches, new data, or memsets.
*/

typedef struct PippenReEncryptParameters
{
	// Per-instance context passed to every HAL file & log function.
	void* FileContextPtr;
	void* LogContextPtr;
	uint8_t* EncryptionKey; // [32]
	uint8_t* DecryptionKey; // [32]

	// The metadata gets edited so must be recompressed. Payload chunks are not recompressed.
	int8_t /* OodleLZ_Compressor */ Compressor;
	int8_t /* OodleLZ_CompressionLevel */ Level;
} PippenReEncryptParameters;

void PippenGetDefaultReEncryptParameters(PippenReEncryptParameters* OutParameters);
/*
	Initializes an options structure with sane defaults.
*/

bool PippenReEncrypt(const char* InPatchFilename, const PippenReEncryptParameters* InParameters);
/*
	Opens the given patch file and overwrites all the encrypted data with either cleartext
	if EncryptionKey is nullptr, or a different cyphertext if EncryptionKey is present.
	
	If the existing patch is cleartext, it will be encrypted using EncryptionKey.
*/

#ifdef __cplusplus
} // extern "C"
#endif
