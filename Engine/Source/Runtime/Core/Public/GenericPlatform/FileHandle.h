// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** 
 * File handle interface. 
**/
class IFileHandle
{
public:
	/** Destructor, also the only way to close the file handle **/
	virtual ~IFileHandle() = default;

	/** Return the current write or read position. **/
	virtual int64		Tell() = 0;
	/** 
	 * Change the current write or read position. 
	 * @param NewPosition	new write or read position
	 * @return				true if the operation completed successfully.
	**/
	virtual bool		Seek(int64 NewPosition) = 0;

	/** 
	 * Change the current write or read position, relative to the end of the file.
	 * @param NewPositionRelativeToEnd	new write or read position, relative to the end of the file should be <=0!
	 * @return							true if the operation completed successfully.
	**/
	virtual bool		SeekFromEnd(int64 NewPositionRelativeToEnd = 0) = 0;

	/** 
	 * Read bytes from the file.
	 * @param Destination	Buffer to holds the results, should be at least BytesToRead in size.
	 * @param BytesToRead	Number of bytes to read into the destination.
	 * @return				true if the operation completed successfully. Returns false if a read is attempted
	 *						while the read position is already at the end of the file.
	 * @remark				If BytesToRead is larger than the bytes remaining in the file from the current read position
	 *						the Read() will return true if the underlying file read could read all remaining bytes.
	**/
	virtual bool		Read(uint8* Destination, int64 BytesToRead) = 0;

	/** 
	 * Read bytes from the file at the given offset.
	 * @param Destination	Buffer to hold the results, should be at least BytesToRead in size.
	 * @param BytesToRead	Number of bytes to read into the destination.
	 * @param Offset		Position in the file to read from, independent of the position reported by Tell(). Must not be
	 *						negative.
	 * @return				true if all BytesToRead bytes were read. Returns false if Offset is negative or if
	 *						Offset + BytesToRead extends past the end of the file. A zero-length read within the file succeeds.
	 * @remark				Unlike Read(), a request that extends past the end of the file is a failure, not a short read;
	 *						callers must clamp BytesToRead to Size() - Offset themselves. The contents of Destination
	 *						are unspecified when ReadAt() returns false.
	 * @remark				The current position reported by Tell() is not changed by ReadAt().
	**/
	virtual bool		ReadAt(uint8* Destination, int64 BytesToRead, int64 Offset) = 0;

	/** 
	 * Write bytes to the file.
	 * @param Source		Buffer to write, should be at least BytesToWrite in size.
	 * @param BytesToWrite	Number of bytes to write.
	 * @return				true if the operation completed successfully.
	**/
	virtual bool		Write(const uint8* Source, int64 BytesToWrite) = 0;

	/**
	 * Write bytes to the file at the given offset.
	 * @param Source		Buffer to write, should be at least BytesToWrite in size. Must not be null.
	 * @param BytesToWrite	Number of bytes to write.
	 * @param Offset		Write position in the file. Must not be negative.
	 * @return				true if the operation completed successfully. Returns false if Source is null (even for a
	 *						zero-length write) or if Offset or BytesToWrite is negative; a zero-length write with a valid
	 *						Source succeeds without touching the file.
	 * @remark				The current position reported by Tell() is not changed by WriteAt().
	 * @remark				Writing at an offset past the end of the file extends the file. The bytes between the old end of the
	 *						file and Offset are undefined: zero on every platform that documents the behaviour, but do not rely on it.
	 * @remark				Not supported on handles that were not opened for writing: the call fails, and may assert
	 *						in checked builds.
	 * @remark				Handles whose transport has no positional write (the network file handles) return false; callers
	 *						can fall back to Seek() and Write().
	 * @remark				Like the rest of this interface, WriteAt() does not make the handle safe for concurrent use;
	 *						callers must serialize calls on the same handle.
	**/
	virtual bool		WriteAt(const uint8* Source, int64 BytesToWrite, int64 Offset) = 0;

	/**
	 * Flushes file handle to disk.
	 * @param bFullFlush	true to flush everything about the file (including its meta-data) with a strong guarantee that it will be on disk by the time this function returns, 
	 *						or false to let the operating/file system have more leeway about when the data actually gets written to disk
	 * @return				true if operation completed successfully.
	**/
	virtual bool		Flush(const bool bFullFlush = false) = 0;

	/** 
	 * Truncate the file to the given size (in bytes).
	 * @param NewSize		Truncated file size (in bytes).
	 * @return				true if the operation completed successfully.
	 * @remark				A NewSize larger than the current size extends the file; the contents of the new bytes are undefined.
	**/
	virtual bool		Truncate(int64 NewSize) = 0;

	/**
	 * Minimizes optional system or process cache kept for the file.
	**/
	virtual void		ShrinkBuffers()
	{
	}

public:
	/////////// Utility Functions. These have a default implementation that uses the pure virtual operations.

	/** Return the total size of the file **/
	CORE_API virtual int64		Size();
};
