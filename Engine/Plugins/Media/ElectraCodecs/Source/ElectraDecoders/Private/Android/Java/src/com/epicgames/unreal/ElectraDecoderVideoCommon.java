// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

package com.epicgames.unreal;

import android.annotation.SuppressLint;
import android.annotation.TargetApi;

import android.os.Build;
import java.io.IOException;
import android.util.Log;
import android.util.SparseArray;

import android.view.Surface;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaCodecList;
import android.media.Image;
import android.media.MediaCodecInfo;
import android.media.MediaCodecInfo.CodecCapabilities;
import android.media.MediaCodecInfo.CodecProfileLevel;
import android.media.MediaFormat;
import java.nio.ByteBuffer;
import java.util.ArrayList;

import com.epicgames.unreal.ElectraAndroidCodecQuirks;



/**
 * Common video decoder.
 *
 * Handles all the video codecs `MediaCodec` provides for us and which we support.
 * The codec to decode is selected when creating the decoder instance, everything
 * from there on out is codec agnostic.
 */
public class ElectraDecoderVideoCommon
{
	private static final String TAG = "[ElectraDecoders]";

	private static final int VideoCodec_Undefined = ElectraDecoderVideoCapabilities.VideoCodec_Undefined;

	/**
	 * Parameters for creating a new decoder instance.
	 */
	public static class FCreateParameters
	{
		public int MaxWidth;
		public int MaxHeight;
		public int MaxFPS;
		public int Width;
		public int Height;
		public boolean bNeedSecure;
		public boolean bNeedTunneling;
		public byte[] CSD0;
		public byte[] CSD1;
		public int NativeDecoderID;
		public android.view.Surface VideoCodecSurface;
		public boolean bSurfaceIsView;
		public FCreateParameters()
		{
			MaxWidth = 0;
			MaxHeight = 0;
			Width = 0;
			Height = 0;
			MaxFPS = 0;
			bNeedSecure = false;
			bNeedTunneling = false;
			NativeDecoderID = 0;
			VideoCodecSurface = null;
		}
	}

	public static class FDecoderInformation
	{
		public int ApiLevel = 0;
		public boolean bIsAdaptive = false;
		public boolean bCanUse_SetOutputSurface = false;
	}

	public class FOutputFormatInfo
	{
		public int Width = 0;
		public int Height = 0;
		public int CropTop = 0;
		public int CropBottom = 0;
		public int CropLeft = 0;
		public int CropRight = 0;
		public int Stride = 0;
		public int SliceHeight = 0;
		public int ColorFormat = 0;
		public int ColorStandard = 0;
		public int ColorRange = 0;
		public int ColorTransfer = 0;
	}

	public class FOutputBufferInfo
	{
		public int BufferIndex = -1;
		public long PresentationTimestamp = -1;
		public int Size = 0;
		public boolean bIsEOS = false;
		public boolean bIsConfig = false;
	}

	private int ActiveCodec;
	private ElectraDecoderVideoCapabilities.FCodecInformation PlatformCodecInfo;
	private ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation> CpuYuvCodecCandidates = new ArrayList<>();
	private ElectraAndroidCodecQuirks.FDecoderQuirks PlatformCodecQuirks;

	private FCreateParameters CreationParameters;
	private FDecoderInformation DecoderInformation;
	private MediaCodec DecoderHandle;
	private boolean bIsInitialized;

	private SparseArray<MediaCodec.BufferInfo> OutputBufferInfos;
	private FOutputFormatInfo CurrentOutputFormatInfo;
	private boolean bDecoderHasSurface;
	private boolean bCpuYuvOutput = false;
	private int CpuYuvFailureTest = 0;


	public ElectraDecoderVideoCommon()
	{
		// The codec is not known until CreateDecoder() is called, so we cannot look up
		// the platform codec information here yet.
		ActiveCodec = VideoCodec_Undefined;
		PlatformCodecInfo = null;
		PlatformCodecQuirks = ElectraAndroidCodecQuirks.GetDecoderQuirks();
		CreationParameters = null;
		DecoderHandle = null;
		OutputBufferInfos = new SparseArray<>();
		CurrentOutputFormatInfo = new FOutputFormatInfo();
		bDecoderHasSurface = false;
		bIsInitialized = false;

		// Create the initial decoder information, which at this point contains the quirks only.
		DecoderInformation = new FDecoderInformation();
		SetupDecoderQuirks();
	}

	private void SetupDecoderQuirks()
	{
		if (DecoderInformation != null && PlatformCodecQuirks != null)
		{
			DecoderInformation.ApiLevel = Build.VERSION.SDK_INT;
			DecoderInformation.bCanUse_SetOutputSurface = PlatformCodecQuirks.bCanUse_SetOutputSurface;
		}
	}

	// Returns every eligible hardware decoder in MediaCodecList order. The stream format is not known
	// yet, so ConfigureDecoder picks a later candidate if the first one rejects it.
	// Codec classification requires API 29.
	// An empty result is not expected on a supported device: every video decoder has had to support
	// COLOR_FormatYUV420Flexible since API 22, so it only means there is no hardware decoder for the
	// mime type at all. There is no fallback; the caller fails decoder creation and the video ends.
	// Enumeration is slow and CPU YUV decoders are recreated on every CSD change, so cache per mime type.
	private static final java.util.HashMap<String, ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation>> CpuYuvCodecCache = new java.util.HashMap<>();

	@TargetApi(29)
	private static ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation> FindCpuYuvCodecs(String MimeType)
	{
		ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation> Candidates = new ArrayList<>();
		if (Build.VERSION.SDK_INT < 29 || MimeType == null)
		{
			return Candidates;
		}
		synchronized (CpuYuvCodecCache)
		{
			ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation> Cached = CpuYuvCodecCache.get(MimeType);
			if (Cached != null)
			{
				return Cached;
			}
		}
		boolean bComplete = true;
		for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos())
		{
			if (info.isEncoder() || info.isAlias() || info.isSoftwareOnly() || !info.isHardwareAccelerated())
			{
				continue;
			}
			// getCapabilitiesForType throws for types the codec does not handle; filter first.
			boolean bHandlesType = false;
			for (String type : info.getSupportedTypes())
			{
				if (type.equalsIgnoreCase(MimeType))
				{
					bHandlesType = true;
					break;
				}
			}
			if (!bHandlesType)
			{
				continue;
			}
			try
			{
				CodecCapabilities caps = info.getCapabilitiesForType(MimeType);
				if (caps == null || caps.colorFormats == null ||
					caps.isFeatureRequired(CodecCapabilities.FEATURE_SecurePlayback) ||
					caps.isFeatureRequired(CodecCapabilities.FEATURE_TunneledPlayback))
				{
					continue;
				}
				for (int color : caps.colorFormats)
				{
					if (color == CodecCapabilities.COLOR_FormatYUV420Flexible)
					{
						ElectraDecoderVideoCapabilities.FCodecInformation result = new ElectraDecoderVideoCapabilities.FCodecInformation();
						result.Info = info;
						result.Caps = caps;
						Candidates.add(result);
						break;
					}
				}
			}
			catch (Exception e)
			{
				// Vendor capability queries have been seen to throw; skip that decoder only.
				Log.w(TAG, "CPU YUV: ignoring decoder " + info.getName() + ": " + e);
				bComplete = false;
			}
		}
		// A list missing a decoder that threw is not cached so the next open retries it.
		if (bComplete)
		{
			synchronized (CpuYuvCodecCache)
			{
				CpuYuvCodecCache.put(MimeType, Candidates);
			}
		}
		return Candidates;
	}

	// InFailureTest is non-zero only in non-shipping builds; see Electra.AndroidCpuYuvFailureTest.
	public int CreateDecoder(int InCodec, boolean useCpuYuvOutput, int InFailureTest)
	{
		bCpuYuvOutput = useCpuYuvOutput;
		CpuYuvFailureTest = InFailureTest;
		DecoderHandle = null;
		DecoderInformation = null;
		bIsInitialized = false;
		OutputBufferInfos = new SparseArray<>();
		CurrentOutputFormatInfo = new FOutputFormatInfo();

		ActiveCodec = InCodec;
		// Which decoder to use was already worked out when the codec list was enumerated, which
		// happens once for all codecs and all instances.
		PlatformCodecInfo = bCpuYuvOutput ? null : ElectraDecoderVideoCapabilities.GetCodecInformation(InCodec);

		try
		{
			if (bCpuYuvOutput)
			{
				String MimeType = ElectraDecoderVideoCapabilities.GetMimeTypeForCodec(InCodec);
				CpuYuvCodecCandidates = FindCpuYuvCodecs(MimeType);
				if (CpuYuvFailureTest == 1)
				{
					Log.w(TAG, "CPU YUV failure test: reporting no hardware decoder");
					CpuYuvCodecCandidates = new ArrayList<>();
				}
				if (CpuYuvCodecCandidates.isEmpty())
				{
					Log.e(TAG, "CPU YUV output requires API 29+ and a hardware decoder supporting flexible YUV420 for " + MimeType);
					return 1;
				}
				// Creation can fail for one decoder only, for example at a concurrent instance limit.
				for (ElectraDecoderVideoCapabilities.FCodecInformation Candidate : CpuYuvCodecCandidates)
				{
					try
					{
						DecoderHandle = MediaCodec.createByCodecName(Candidate.Info.getName());
						PlatformCodecInfo = Candidate;
						break;
					}
					catch (Exception e)
					{
						Log.w(TAG, "CPU YUV: decoder " + Candidate.Info.getName() + " failed to create: " + e);
					}
				}
				if (DecoderHandle == null)
				{
					Log.e(TAG, "CPU YUV: no hardware decoder could be created for " + MimeType);
					return 1;
				}
				DecoderInformation = new FDecoderInformation();
				DecoderInformation.bIsAdaptive = false;
				SetupDecoderQuirks();
			}
			else if (PlatformCodecInfo != null)
			{
				String DecoderName = PlatformCodecInfo.Info.getName();

				// This is how we get information on the decoder's capabilities. What is needed to
				// decide whether a stream can be decoded at all has been gathered already, see ElectraDecoderVideoCapabilities.
				boolean bAdaptive = PlatformCodecInfo.Caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_AdaptivePlayback);
				/*
					boolean bSecure = PlatformCodecInfo.Caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_SecurePlayback);
					boolean bTunneled = PlatformCodecInfo.Caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_TunneledPlayback);
					int [] ColorFmts = PlatformCodecInfo.Caps.colorFormats;
					MediaCodecInfo.CodecProfileLevel [] ProfLev = PlatformCodecInfo.Caps.profileLevels;
				*/

				// Create the decoder
				DecoderHandle = MediaCodec.createByCodecName(DecoderName);
				if (DecoderHandle != null)
				{
					// Remember the decoder capabilities
					DecoderInformation = new FDecoderInformation();
					DecoderInformation.bIsAdaptive = bAdaptive;
					SetupDecoderQuirks();
				}
				else
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to create decoder by name");
					return 1;
				}
			}
			else
			{
				// No decoder found.
				Log.w(TAG, "ElectraDecoderVideoCommon: No suitable decoder found");
				return 1;
			}
		}
		catch(Exception e)
		{
			Log.w(TAG, "ElectraDecoderVideoCommon: Failed to create decoder");
			e.printStackTrace();
			return 1;
		}
		return 0;
	}


	public int ConfigureDecoder(FCreateParameters InCreateParams)
	{
		if (DecoderHandle == null || DecoderInformation == null || PlatformCodecInfo == null)
		{
			Log.w(TAG, "ElectraDecoderVideoCommon: No decoder instance to configure has been created yet");
			return 1;
		}

		String MimeType = ElectraDecoderVideoCapabilities.GetMimeTypeForCodec(ActiveCodec);
		if (MimeType == null)
		{
			Log.w(TAG, "ElectraDecoderVideoCommon: Unsupported codec to configure the decoder for");
			return 1;
		}

		try
		{
			CreationParameters = InCreateParams;
			if (bCpuYuvOutput && (Build.VERSION.SDK_INT < 29 || InCreateParams.VideoCodecSurface != null ||
				InCreateParams.bNeedSecure || InCreateParams.bNeedTunneling))
			{
				Log.e(TAG, "CPU YUV output requires API 29+, no Surface and unprotected, non-tunneled decoding");
				return 1;
			}

			// Create decoder configuration object
			int MaxWidth  =  InCreateParams.MaxWidth > 0 ? InCreateParams.MaxWidth  : 1920;
			int MaxHeight = InCreateParams.MaxHeight > 0 ? InCreateParams.MaxHeight : 1088;
			int Width  = InCreateParams.Width > 0  ? InCreateParams.Width : MaxWidth;
			int Height = InCreateParams.Height > 0 ? InCreateParams.Height : MaxHeight;
			MediaFormat Format = MediaFormat.createVideoFormat(MimeType, Width, Height);
			// Add additional keys
			if (DecoderInformation.bIsAdaptive)
			{
				// See: https://developer.android.com/reference/android/media/MediaFormat.html
				Format.setInteger(MediaFormat.KEY_MAX_WIDTH, MaxWidth);
				Format.setInteger(MediaFormat.KEY_MAX_HEIGHT, MaxHeight);
			}
			else
			{
				// Non-adaptive decoders need the CSD set in the configuration.
				// Adaptive decoders get the CSD inband, prepended to every sync sample.
				if (InCreateParams.CSD0 != null && InCreateParams.CSD0.length != 0)
				{
					ByteBuffer Csd0 = ByteBuffer.wrap(InCreateParams.CSD0);
					Format.setByteBuffer("csd-0", Csd0);
					// Set CSD1 only when it exists and we have set CSD0. This is used by H.264
					// only, which puts the PPS there. Other codecs have everything in CSD0.
					if (InCreateParams.CSD1 != null && InCreateParams.CSD1.length != 0)
					{
						ByteBuffer Csd1 = ByteBuffer.wrap(InCreateParams.CSD1);
						Format.setByteBuffer("csd-1", Csd1);
					}
				}
			}
			// Ask for low-latency.
//			Format.setInteger("low-latency", 1);

			if (bCpuYuvOutput)
			{
				Format.setInteger(MediaFormat.KEY_COLOR_FORMAT, CodecCapabilities.COLOR_FormatYUV420Flexible);
				// The current decoder first, then candidates whose capabilities accept the format, then the rest.
				// isFormatSupported() is stricter than configure() about alignment, so it only orders; every
				// candidate is tried.
				ArrayList<ElectraDecoderVideoCapabilities.FCodecInformation> Order = new ArrayList<>();
				Order.add(PlatformCodecInfo);
				for (int Pass = 0; Pass < 2; ++Pass)
				{
					for (ElectraDecoderVideoCapabilities.FCodecInformation Candidate : CpuYuvCodecCandidates)
					{
						if (Candidate == PlatformCodecInfo)
						{
							continue;
						}
						boolean bSupported = false;
						try
						{
							bSupported = Candidate.Caps.isFormatSupported(Format);
						}
						catch (Exception e)
						{
							// Treated as unsupported; the candidate is still tried in the second pass.
						}
						if (bSupported == (Pass == 0))
						{
							Order.add(Candidate);
						}
					}
				}
				boolean bConfigured = false;
				for (ElectraDecoderVideoCapabilities.FCodecInformation Candidate : Order)
				{
					try
					{
						if (Candidate != PlatformCodecInfo || DecoderHandle == null)
						{
							// Release first: some devices limit concurrent hardware decoder instances.
							if (DecoderHandle != null)
							{
								DecoderHandle.release();
								DecoderHandle = null;
							}
							DecoderHandle = MediaCodec.createByCodecName(Candidate.Info.getName());
							PlatformCodecInfo = Candidate;
						}
						if (CpuYuvFailureTest == 2)
						{
							throw new IllegalStateException("CPU YUV failure test: configure rejected");
						}
						DecoderHandle.configure(Format, null, null, 0);
						bConfigured = true;
						break;
					}
					catch (Exception e)
					{
						Log.w(TAG, "CPU YUV: decoder " + Candidate.Info.getName() + " failed: " + e);
						if (DecoderHandle != null)
						{
							DecoderHandle.release();
							DecoderHandle = null;
						}
					}
				}
				if (!bConfigured)
				{
					throw new IllegalArgumentException("CPU YUV: no hardware decoder accepted the requested dimensions and flexible YUV420 format");
				}
				bDecoderHasSurface = false;
				Log.i(TAG, "CPU YUV hardware decoder: " + PlatformCodecInfo.Info.getName());
			}
			else
			{
				// Configure the decoder
				android.view.Surface OutputSurface = InCreateParams.VideoCodecSurface;
				bDecoderHasSurface = (OutputSurface != null);
				DecoderHandle.configure(Format, OutputSurface, null, 0);
			}
			bIsInitialized = true;

			// We are not storing any outside surface reference (we only hand it through to the decoder)
			CreationParameters.VideoCodecSurface = null;
		}
		catch(Exception e)
		{
			if (DecoderHandle != null)
			{
				DecoderHandle.release();
				DecoderHandle = null;
			}
			Log.w(TAG, "ElectraDecoderVideoCommon: Failed to configure the decoder");
			e.printStackTrace();
			return 1;
		}
		return 0;
	}


	@TargetApi(23)
	public int SetOutputSurface(android.view.Surface NewVideoCodecSurface)
	{
		if (Build.VERSION.SDK_INT >= 23 && bIsInitialized && NewVideoCodecSurface != null)
		{
			try
			{
				bDecoderHasSurface = true;
				DecoderHandle.setOutputSurface(NewVideoCodecSurface);
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to set decoder output surface");
				e.printStackTrace();
				return 1;
			}
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int ReleaseDecoder()
	{
		if (DecoderHandle != null)
		{
			try
			{
				// Release the decoder
				DecoderHandle.release();
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to release decoder");
				e.printStackTrace();
				return 1;
			}
			DecoderHandle = null;
			bIsInitialized = false;
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int release()
	{
		ReleaseDecoder();
		return 0;
	}


	public int Start()
	{
		if (bIsInitialized)
		{
			try
			{
				// Start the decoder
				DecoderHandle.start();
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to start decoder");
				e.printStackTrace();
				return 1;
			}
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int Stop()
	{
		if (bIsInitialized)
		{
			try
			{
				// Stop the decoder
				DecoderHandle.stop();
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to stop decoder");
				e.printStackTrace();
				return 1;
			}
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int Flush()
	{
		if (bIsInitialized)
		{
			try
			{
				// Flush the decoder
				DecoderHandle.flush();
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to flush decoder");
				e.printStackTrace();
				return 1;
			}

			// Clear the current infos by creating new empty structures.
			OutputBufferInfos = new SparseArray<>();
			// NOTE: Flushing does not invalidate the current output configuration. Do not clear it.
			// CurrentOutputFormatInfo = new FOutputFormatInfo();
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int Reset()
	{
		if (bIsInitialized)
		{
			try
			{
				// Reset the decoder
				DecoderHandle.reset();
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to reset decoder");
				e.printStackTrace();
				return 1;
			}
			return 0;
		}
		else
		{
			return 1;
		}
	}


	public int DequeueInputBuffer(int InTimeoutUsec)
	{
		if (bIsInitialized)
		{
			int BufferIndex = -1;
			try
			{
				BufferIndex = DecoderHandle.dequeueInputBuffer(InTimeoutUsec);
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to dequeue input buffer");
				e.printStackTrace();
				return -10000;
			}
			return BufferIndex;
		}
		else
		{
			return -10001;
		}
	}


	public int QueueInputBuffer(int InBufferIndex, long InTimestampUSec, byte[] InAccessUnit)
	{
		if (bIsInitialized)
		{
			if (InBufferIndex >= 0)
			{
				try
				{
					int SizeOfAU = InAccessUnit.length;
					ByteBuffer Buffer = DecoderHandle.getInputBuffer(InBufferIndex);
					Buffer.put(InAccessUnit);
					DecoderHandle.queueInputBuffer(InBufferIndex, 0, SizeOfAU, InTimestampUSec, 0);
				}
				catch(Exception e)
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to queue input buffer");
					e.printStackTrace();
					return -10000;
				}
				return 0;
			}
			else
			{
				return -10002;
			}
		}
		else
		{
			return -10001;
		}
	}


	public int QueueCSDInputBuffer(int InBufferIndex, long InTimestampUSec, byte[] InCSD)
	{
		if (bIsInitialized)
		{
			if (InBufferIndex >= 0)
			{
				try
				{
					int SizeOfCSD = InCSD.length;
					ByteBuffer Buffer = DecoderHandle.getInputBuffer(InBufferIndex);
					Buffer.put(InCSD);
					DecoderHandle.queueInputBuffer(InBufferIndex, 0, SizeOfCSD, InTimestampUSec, MediaCodec.BUFFER_FLAG_CODEC_CONFIG);
				}
				catch(Exception e)
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to queue CSD input buffer");
					e.printStackTrace();
					return -10000;
				}
				return 0;
			}
			else
			{
				return -10002;
			}
		}
		else
		{
			return -10001;
		}
	}


	public int QueueEOSInputBuffer(int InBufferIndex, long InTimestampUSec)
	{
		if (bIsInitialized)
		{
			if (InBufferIndex >= 0)
			{
				try
				{
					ByteBuffer Buffer = DecoderHandle.getInputBuffer(InBufferIndex);
					Buffer.clear();
					DecoderHandle.queueInputBuffer(InBufferIndex, 0, 0, InTimestampUSec, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
				}
				catch(Exception e)
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to queue EOS input buffer");
					e.printStackTrace();
					return -10000;
				}
				return 0;
			}
			else
			{
				return -10002;
			}
		}
		else
		{
			return -10001;
		}
	}


	public FDecoderInformation GetDecoderInformation()
	{
		return DecoderInformation;
	}


	private FOutputFormatInfo GetOutputFormatInfoFromFormat(MediaFormat Format)
	{
		FOutputFormatInfo NewFormatInfo = new FOutputFormatInfo();
		if (Format.containsKey(MediaFormat.KEY_WIDTH))
		{
			NewFormatInfo.Width = Format.getInteger(MediaFormat.KEY_WIDTH);
		}
		if (Format.containsKey(MediaFormat.KEY_HEIGHT))
		{
			NewFormatInfo.Height = Format.getInteger(MediaFormat.KEY_HEIGHT);
		}
		if (Format.containsKey("slice-height"))	// MediaFormat.KEY_SLICE_HEIGHT  with API level 23 only...
		{
			NewFormatInfo.SliceHeight = Format.getInteger("slice-height");
		}
		if (Format.containsKey("stride"))	// MediaFormat.KEY_STRIDE  with API level 23 only...
		{
			NewFormatInfo.Stride = Format.getInteger("stride");
		}
		if (Format.containsKey(MediaFormat.KEY_COLOR_FORMAT))
		{
			NewFormatInfo.ColorFormat = Format.getInteger(MediaFormat.KEY_COLOR_FORMAT);
		}
		if (Build.VERSION.SDK_INT >= 24)
		{
			if (Format.containsKey(MediaFormat.KEY_COLOR_STANDARD))
			{
				NewFormatInfo.ColorStandard = Format.getInteger(MediaFormat.KEY_COLOR_STANDARD);
			}
			if (Format.containsKey(MediaFormat.KEY_COLOR_RANGE))
			{
				NewFormatInfo.ColorRange = Format.getInteger(MediaFormat.KEY_COLOR_RANGE);
			}
			if (Format.containsKey(MediaFormat.KEY_COLOR_TRANSFER))
			{
				NewFormatInfo.ColorTransfer = Format.getInteger(MediaFormat.KEY_COLOR_TRANSFER);
			}
		}
		// See: https://developer.android.com/reference/android/media/MediaCodec#accessing-raw-video-bytebuffers-on-older-devices
		if (Format.containsKey("crop-left") && Format.containsKey("crop-right") && Format.containsKey("crop-top") && Format.containsKey("crop-bottom"))
		{
			NewFormatInfo.CropLeft = Format.getInteger("crop-left");
			NewFormatInfo.CropRight = Format.getInteger("crop-right");
			NewFormatInfo.CropTop  = Format.getInteger("crop-top");
			NewFormatInfo.CropBottom = Format.getInteger("crop-bottom");
		}
		else
		{
			NewFormatInfo.CropLeft = 0;
			NewFormatInfo.CropTop = 0;
			NewFormatInfo.CropRight = NewFormatInfo.Width - 1;
			NewFormatInfo.CropBottom = NewFormatInfo.Height - 1;
		}
		return NewFormatInfo;
	}


	public FOutputFormatInfo GetOutputFormatInfo(int InOutputBufferIndex)
	{
		if (InOutputBufferIndex < 0)
		{
			return CurrentOutputFormatInfo;
		}
		if (bIsInitialized)
		{
			MediaFormat Format = DecoderHandle.getOutputFormat(InOutputBufferIndex);
			return GetOutputFormatInfoFromFormat(Format);
		}
		return null;
	}


	public FOutputBufferInfo DequeueOutputBuffer(int InTimeoutUsec)
	{
		if (bIsInitialized)
		{
			FOutputBufferInfo OutputBufferInfo = new FOutputBufferInfo();
			MediaCodec.BufferInfo Info = new MediaCodec.BufferInfo();
			try
			{
				OutputBufferInfo.BufferIndex = DecoderHandle.dequeueOutputBuffer(Info, InTimeoutUsec);
				// If there is output we need to remember the buffer metadata for later.
				if (OutputBufferInfo.BufferIndex >= 0)
				{
					OutputBufferInfo.PresentationTimestamp = Info.presentationTimeUs;
					OutputBufferInfo.Size = Info.size;
					OutputBufferInfo.bIsEOS = (Info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
					OutputBufferInfo.bIsConfig = (Info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0;
					OutputBufferInfos.put(OutputBufferInfo.BufferIndex, Info);
				}
				else if (OutputBufferInfo.BufferIndex == MediaCodec.INFO_TRY_AGAIN_LATER)				// -1
				{
					// Have no output yet.
				}
				else if (OutputBufferInfo.BufferIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED)			// -2
				{
					MediaFormat Format = DecoderHandle.getOutputFormat();
					CurrentOutputFormatInfo = GetOutputFormatInfoFromFormat(Format);
				}
				else if (OutputBufferInfo.BufferIndex == MediaCodec.INFO_OUTPUT_BUFFERS_CHANGED)		// -3
				{
					// This is deprecated with API level 21 and of no real value to us.
				}
			}
			catch(Exception e)
			{
				Log.w(TAG, "ElectraDecoderVideoCommon: Failed to dequeue output buffer");
				e.printStackTrace();
				return null;
			}
			return OutputBufferInfo;
		}
		return null;
	}


	// Native code holds the codec ownership lock through Image.close and output release.
	public Image GetOutputImage(int index)
	{
		if (!bCpuYuvOutput || !bIsInitialized || OutputBufferInfos.get(index) == null)
		{
			return null;
		}
		try
		{
			return DecoderHandle.getOutputImage(index);
		}
		catch (Exception e)
		{
			Log.e(TAG, "Failed to obtain public CPU YUV image", e);
			return null;
		}
	}

	public byte[] GetOutputBuffer(int InOutputBufferIndex)
	{
		byte[] Data = null;
		if (bIsInitialized && InOutputBufferIndex >= 0)
		{
			MediaCodec.BufferInfo Info = OutputBufferInfos.get(InOutputBufferIndex);
			if (Info != null)
			{
				try
				{
					ByteBuffer outBuffer = DecoderHandle.getOutputBuffer(InOutputBufferIndex);
					if (outBuffer != null)
					{
						Data = new byte[Info.size];
						outBuffer.get(Data);
					}
				}
				catch(Exception e)
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to get output buffer");
					e.printStackTrace();
					return null;
				}
			}
		}
		return Data;
	}


	public int ReleaseOutputBuffer(int InOutputBufferIndex, boolean bRender, long releaseAt)
	{
		if (bIsInitialized && InOutputBufferIndex >= 0)
		{
			MediaCodec.BufferInfo Info = OutputBufferInfos.get(InOutputBufferIndex);
			if (Info != null)
			{
				OutputBufferInfos.delete(InOutputBufferIndex);

				// If the decoder has no output surface we cannot release the buffer to it!
				bRender &= bDecoderHasSurface;

				try
				{
					boolean bDoRender = bRender == true && (Info.size != 0) && ((Info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != MediaCodec.BUFFER_FLAG_CODEC_CONFIG);
					if (releaseAt < 0 || bDoRender == false)
					{
						if (bDoRender && CreationParameters.bSurfaceIsView)
						{
							// We use a timed output instead of the un-timed one because that one seems to use PTS values gathered from the sample(??) that of course do
							// not correclate to "realtime within 1s" - and trigger warnings in logcat...
							DecoderHandle.releaseOutputBuffer(InOutputBufferIndex, System.nanoTime());
						}
						else
						{
							DecoderHandle.releaseOutputBuffer(InOutputBufferIndex, bDoRender);
						}
					}
					else
					{
						DecoderHandle.releaseOutputBuffer(InOutputBufferIndex, releaseAt);
					}
				}
				catch(Exception e)
				{
					Log.w(TAG, "ElectraDecoderVideoCommon: Failed to release buffer to surface");
					e.printStackTrace();
					return 1;
				}
				return 0;
			}
			else
			{
				return -10000;
			}
		}
		return 1;
	}
}

