// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal.download.asyncdownloader;

import androidx.annotation.Nullable;

import java.io.File;
import java.net.URL;

public interface AsyncDownloadRequestListener {
    public void OnStart(String Id, URL Url, long StartingOffset, long TotalBytes);
	public void OnProgress(String Id, long BytesDownloadedSoFar, long TotalBytes);
	public void OnSuccess(String Id, File File);
	public void OnError(String Id, Throwable Error, @Nullable URL LastTriedUrl);
	public void OnPaused(String Id);
}
