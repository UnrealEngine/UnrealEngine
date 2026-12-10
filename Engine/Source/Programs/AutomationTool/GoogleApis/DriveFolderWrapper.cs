// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;

namespace DriveHelper;

public class DriveFolderWrapper
{
	protected DriveServiceHelper ServiceHelper;
	/// <summary>
	/// Whether a file with the matching FolderID exists
	/// </summary>
	public bool Exists
	{
		get
		{
			return ServiceHelper.DoesFileExist(FolderID);
		}
	}

	/// <summary>
	/// The file ID for our wrapped folder. Not guaranteed to represent an existing folder in the Drive.
	/// </summary>
	public string FolderID
	{
		get; protected set;
	}

	/// <summary>
	/// A convenient wrapper that represents an existing folder in Google Drive and provides common functions one may need in the context of working within that folder.
	/// </summary>
	public DriveFolderWrapper(DriveServiceHelper InServiceHelper, string ExistingFolderID)
	{
		ServiceHelper = InServiceHelper;
		FolderID = ExistingFolderID;
		// TODO check/handle if folder doesnt exist
	}

	/// <summary>
	/// A convenient wrapper that creates a new folder in Google Drive and provides common functions one may need in the context of working within that folder.
	/// </summary>
	public DriveFolderWrapper(DriveServiceHelper InServiceHelper, string NewFolderName, string ParentFolderID)
	{
		ServiceHelper = InServiceHelper;
		FolderID = ServiceHelper.CreateFolder(NewFolderName, ParentFolderID);
		// TODO check/handle if folder doesn't exist
	}

	/// <summary>
	/// Creates a new folder within this folder and returns the new folder's ID.
	/// </summary>
	public string CreateSubFolder(string FolderName)
	{
		return ServiceHelper.CreateFolder(FolderName, FolderID);
	}

	/// <summary>
	/// Gets a file metadata object that represents the wrapped folder (which is not guaranteed to exist)
	/// </summary>
	public Google.Apis.Drive.v3.Data.File Get()
	{
		return ServiceHelper.GetFile(FolderID, new string[] { "id", "name", "parents" });
	}

	/// <summary>
	/// Returns true if any file within this folder has the exact FileName
	/// </summary>
	public bool ContainsFileNamed(string FileName)
	{
		List<Google.Apis.Drive.v3.Data.File> ContainedFiles = ListFiles();
		foreach (Google.Apis.Drive.v3.Data.File LocalFile in ContainedFiles)
		{
			if (LocalFile.Name == FileName)
			{
				return true;
			}
		}
		return false;
	}

	/// <summary>
	/// Returns metadata objects for all files whose parents include this folder
	/// </summary>
	public List<Google.Apis.Drive.v3.Data.File> ListFiles()
	{
		return ServiceHelper.SearchFiles("'" + FolderID + "' in parents");
	}

	/// <summary>
	/// Uploads a file to the wrapped Google Drive folder
	/// </summary>
	public string UploadFile(FileInfo FileToUpload, MIMETypes FileType)
	{
		return UploadFile(FileToUpload, FileToUpload.Name, FileType);
	}

	/// <summary>
	/// Uploads a file as the given UploadedFileName to the wrapped Google Drive folder
	/// </summary>
	public string UploadFile(FileInfo FileToUpload, string UploadedFileName, MIMETypes FileType)
	{
		return ServiceHelper.UploadFile(FileToUpload, UploadedFileName, FolderID, FileType);
	}
}
