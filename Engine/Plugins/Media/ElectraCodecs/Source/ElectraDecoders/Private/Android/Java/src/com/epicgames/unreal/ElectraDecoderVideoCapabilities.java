// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

package com.epicgames.unreal;

import android.annotation.SuppressLint;
import android.annotation.TargetApi;

import android.os.Build;
import java.util.ArrayList;
import android.util.Log;
import android.util.Range;

import android.media.MediaCodecList;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecInfo.CodecCapabilities;
import android.media.MediaCodecInfo.CodecProfileLevel;
import android.media.MediaCodecInfo.VideoCapabilities;
import android.media.MediaFormat;


/**
 * Video decoder capability enumeration.
 *
 * Walks the device's codec list once and remembers, for every video codec we support, which
 * decoder would be used and what that decoder is capable of. Enumerating the codec list is
 * expensive and the answer cannot change while the process is alive, so this is done exactly
 * once and cached.
 */
public class ElectraDecoderVideoCapabilities
{
	private static final String TAG = "[ElectraDecoders]";

	/**
	 * The largest frame we would ever want to decode.
	 * Anything larger is bound to report a lower decodable frame rate which is not what we want.
	 * Keep at 16 multiples!
	 */
	private static final int MaxCheckedWidth = 4096;
	private static final int MaxCheckedHeight = 2160;

	/**
	 * The video codecs we support.
	 * NOTE: Keep in sync with the EElectraAndroidVideoCodec enum!!!
	 */
	public static final int VideoCodec_Undefined = 0;
	public static final int VideoCodec_AVC = 1;
	public static final int VideoCodec_HEVC = 2;
	public static final int VideoCodec_VP8 = 3;
	public static final int VideoCodec_VP9 = 4;
	public static final int VideoCodec_AV1 = 5;
	public static final int VideoCodec_Num = 6;

	/**
	 * Capabilities of the decoder that would be used for one codec.
	 */
	public static class FCodecCapabilities
	{
		public boolean bIsAvailable = false;
		public boolean bIsAdaptive = false;
		public boolean bIsSecure = false;
		public boolean bIsSoftwareOnly = false;
		public String DecoderName = "";
		public int MinWidth = 0;
		public int MinHeight = 0;
		public int MaxWidth = 0;
		public int MaxHeight = 0;
		public int WidthAlignment = 1;
		public int HeightAlignment = 1;
		public int MaxFrameRate = 0;
		public long MaxPixelsPerSecond = 0;
		public int[] Profiles = new int[0];
		public int[] Levels = new int[0];
		public int[] Tiers = new int[0];
		public int[] BitDepths = new int[0];
	}

	/**
	 * The decoder that was picked for a codec, for the decoder implementation to create.
	 */
	public static class FCodecInformation
	{
		public MediaCodecInfo Info;
		public MediaCodecInfo.CodecCapabilities Caps;
	}


	private static boolean bIsInitialized = false;
	private static FCodecInformation[] CodecInformations = new FCodecInformation[VideoCodec_Num];
	private static FCodecCapabilities[] CodecCapabilities = new FCodecCapabilities[VideoCodec_Num];


	public static final String GetMimeTypeForCodec(int InCodec)
	{
		switch(InCodec)
		{
			case VideoCodec_AVC:	return MediaFormat.MIMETYPE_VIDEO_AVC;
			case VideoCodec_HEVC:	return MediaFormat.MIMETYPE_VIDEO_HEVC;
			case VideoCodec_VP8:	return MediaFormat.MIMETYPE_VIDEO_VP8;
			case VideoCodec_VP9:	return MediaFormat.MIMETYPE_VIDEO_VP9;
			case VideoCodec_AV1:	return "video/av01";	// MediaFormat.MIMETYPE_VIDEO_AV1;
			default:				return null;
		}
	}


	/**
	 * Enumerates the device's decoders and remembers what was found.
	 * Safe to call repeatedly, only the first call does any work.
	 */
	public static synchronized void Initialize()
	{
		if (bIsInitialized)
		{
			return;
		}
		bIsInitialized = true;

		for(int i=0; i<VideoCodec_Num; ++i)
		{
			CodecCapabilities[i] = new FCodecCapabilities();
		}

		try
		{
			// Iterate over the codec list, picking a decoder for every MIME type we care about.
			SelectCodecs();
			// Then interrogate whatever we found.
			for(int i=0; i<VideoCodec_Num; ++i)
			{
				if (CodecInformations[i] != null)
				{
					GatherCapabilities(i, CodecInformations[i], CodecCapabilities[i]);
				}
			}
		}
		catch(Exception e)
		{
			Log.w(TAG, "ElectraDecoderVideoCapabilities: Failed to enumerate device video decoders");
			e.printStackTrace();
		}
	}


	private static final void SelectCodecs()
	{
		// ALL_CODECS rather than REGULAR_CODECS. REGULAR_CODECS is the list as it was before API
		// level 21 and leaves out anything a device has added since.
		MediaCodecList cl = new MediaCodecList(MediaCodecList.ALL_CODECS);
		MediaCodecInfo[] codecInfos = cl.getCodecInfos();
		int numCodecs = codecInfos.length;
		for(int i=0; i<numCodecs; ++i)
		{
			if (codecInfos[i].isEncoder())
			{
				continue;
			}

			// If this is an alias for another decoder (starting with API level 29, aka "Q") we skip it.
			if (Build.VERSION.SDK_INT >= 29)
			{
				if (codecInfos[i].isAlias())
				{
					continue;
				}
			}

			String[] types = codecInfos[i].getSupportedTypes();
			for(int j=0; j<types.length; ++j)
			{
				// Start at 1, leave 0 (== `Undefined`) at default values for simplicity.
				for(int Codec=1; Codec<VideoCodec_Num; ++Codec)
				{
					// The codec list is sorted from "best" to "worst".
					// Assuming this to be true we keep the first one matching the MIME type.
					if (CodecInformations[Codec] != null)
					{
						continue;
					}
					String MimeType = GetMimeTypeForCodec(Codec);
					if (MimeType != null && types[j].equalsIgnoreCase(MimeType))
					{
						// Note that a device may list two decoders for the same MIME type, one of
						// which supports the "low-latency" feature (API level 30 and up) and one
						// which does not, and the one that does is not necessarily listed first.
						// Should we ever want that feature we cannot simply take the first match
						// but have to look for it in a pass of its own.
						try
						{
							MediaCodecInfo.CodecCapabilities Caps = codecInfos[i].getCapabilitiesForType(types[j]);
							if (!IsUsableAsPlainDecoder(codecInfos[i], Caps))
							{
								continue;
							}
							FCodecInformation Info = new FCodecInformation();
							Info.Info = codecInfos[i];
							Info.Caps = Caps;
							CodecInformations[Codec] = Info;
						}
						catch(Exception e)
						{
							// A decoder that will not tell us about itself is of no use to us.
						}
					}
				}
			}
		}
	}


	/**
	 * Whether this decoder can be driven the way we drive it, which is buffers in, buffers out.
	 *
	 * Because we enumerate with ALL_CODECS the list contains decoders that cannot do that at all:
	 *
	 *   - A secure decoder needs a MediaCrypto and puts its output into a protected Surface. There
	 *     is no way to get a decoded frame back out of one, and configure() throws without the
	 *     MediaCrypto to begin with.
	 *   - A tunneled decoder hands its output straight to the display and audio hardware, so again
	 *     nothing ever comes back to us.
	 *
	 * Leaving these in would give us a decoder that fails to configure and since we keep the
	 * first decoder we find per MIME type, one of these would also have us report its frame sizes,
	 * profiles and levels etc.
	 */
	private static final boolean IsUsableAsPlainDecoder(MediaCodecInfo InInfo, MediaCodecInfo.CodecCapabilities InCaps)
	{
		try
		{
			if (InCaps.isFeatureRequired(MediaCodecInfo.CodecCapabilities.FEATURE_SecurePlayback) ||
				InCaps.isFeatureRequired(MediaCodecInfo.CodecCapabilities.FEATURE_TunneledPlayback))
			{
				return false;
			}
		}
		catch(Exception e)
		{
			// No answer, so all we have to go by is the name below.
		}
		// Not every vendor sets the required flags the way they should, but the ".secure" suffix
		// in the name of a secure decoder is a convention they all follow.
		String Name = InInfo.getName();
		return Name == null || !Name.endsWith(".secure");
	}


	private static final void GatherCapabilities(int InCodec, FCodecInformation InInfo, FCodecCapabilities OutCaps)
	{
		OutCaps.bIsAvailable = true;
		OutCaps.DecoderName = InInfo.Info.getName();
		try
		{
			OutCaps.bIsAdaptive = InInfo.Caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_AdaptivePlayback);
			OutCaps.bIsSecure = InInfo.Caps.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_SecurePlayback);
		}
		catch(Exception e)
		{
		}
		if (Build.VERSION.SDK_INT >= 29)
		{
			try
			{
				OutCaps.bIsSoftwareOnly = InInfo.Info.isSoftwareOnly();
			}
			catch(Exception e)
			{
			}
		}

		// Frame sizes and rates.
		try
		{
			VideoCapabilities vc = InInfo.Caps.getVideoCapabilities();
			if (vc != null)
			{
				Range<Integer> Widths = vc.getSupportedWidths();
				Range<Integer> Heights = vc.getSupportedHeights();
				OutCaps.MinWidth = Widths.getLower().intValue();
				OutCaps.MaxWidth = Widths.getUpper().intValue();
				OutCaps.MinHeight = Heights.getLower().intValue();
				OutCaps.MaxHeight = Heights.getUpper().intValue();
				OutCaps.WidthAlignment = vc.getWidthAlignment();
				OutCaps.HeightAlignment = vc.getHeightAlignment();

				// Look no further than the largest frame we care about. Both limits are multiples
				// of 16 so they cannot fall foul of a decoder's frame size alignment.
				if (OutCaps.MaxWidth > MaxCheckedWidth && MaxCheckedWidth >= OutCaps.MinWidth)
				{
					OutCaps.MaxWidth = MaxCheckedWidth;
				}
				if (OutCaps.MaxHeight > MaxCheckedHeight && MaxCheckedHeight >= OutCaps.MinHeight)
				{
					OutCaps.MaxHeight = MaxCheckedHeight;
				}

				// The largest width and the largest height are not necessarily supported at the
				// same time, so we have to ask what height is left when going as wide as we want to.
				int MaxW = OutCaps.MaxWidth;
				int MaxH = OutCaps.MaxHeight;
				try
				{
					MaxH = Math.min(MaxH, vc.getSupportedHeightsFor(MaxW).getUpper().intValue());
				}
				catch(Exception e)
				{
				}

				// Get the frame rate at that size, which already accounts for the decoder's throughput.
				// Asking for the frame rate in general would give us the rate it manages on a small
				// image, which is not useful to gate a stream with.
				double MaxRate = 0.0;
				try
				{
					MaxRate = vc.getSupportedFrameRatesFor(MaxW, MaxH).getUpper().doubleValue();
				}
				catch(Exception e)
				{
					try
					{
						MaxRate = vc.getSupportedFrameRates().getUpper().doubleValue();
					}
					catch(Exception e2)
					{
					}
				}
				if (MaxRate > 0.0)
				{
					OutCaps.MaxWidth = MaxW;
					OutCaps.MaxHeight = MaxH;
					OutCaps.MaxFrameRate = (int)Math.floor(MaxRate);
					OutCaps.MaxPixelsPerSecond = (long)((double)MaxW * (double)MaxH * MaxRate);
				}
			}
		}
		catch(Exception e)
		{
			Log.w(TAG, "ElectraDecoderVideoCapabilities: Failed to get video capabilities of " + OutCaps.DecoderName);
			e.printStackTrace();
		}

		// Profiles and levels, translated from Android's values to those of the standard.
		try
		{
			MediaCodecInfo.CodecProfileLevel[] ProfileLevels = InInfo.Caps.profileLevels;
			if (ProfileLevels != null)
			{
				// Quadruples of profile, level, tier and bit depth. Only the highest level of
				// every distinct profile, tier and bit depth is of interest.
				ArrayList<int[]> Found = new ArrayList<>();
				for(int i=0; i<ProfileLevels.length; ++i)
				{
					int[] Translated = TranslateProfileLevel(InCodec, ProfileLevels[i].profile, ProfileLevels[i].level);
					if (Translated == null)
					{
						continue;
					}
					boolean bMerged = false;
					for(int j=0; j<Found.size(); ++j)
					{
						int[] Existing = Found.get(j);
						if (Existing[0] == Translated[0] && Existing[2] == Translated[2] && Existing[3] == Translated[3])
						{
							if (Translated[1] > Existing[1])
							{
								Existing[1] = Translated[1];
							}
							bMerged = true;
							break;
						}
					}
					if (!bMerged)
					{
						Found.add(Translated);
					}
				}
				int Num = Found.size();
				OutCaps.Profiles = new int[Num];
				OutCaps.Levels = new int[Num];
				OutCaps.Tiers = new int[Num];
				OutCaps.BitDepths = new int[Num];
				for(int i=0; i<Num; ++i)
				{
					OutCaps.Profiles[i] = Found.get(i)[0];
					OutCaps.Levels[i] = Found.get(i)[1];
					OutCaps.Tiers[i] = Found.get(i)[2];
					OutCaps.BitDepths[i] = Found.get(i)[3];
				}
			}
		}
		catch(Exception e)
		{
			Log.w(TAG, "ElectraDecoderVideoCapabilities: Failed to get profiles and levels of " + OutCaps.DecoderName);
			e.printStackTrace();
		}
	}


	/**
	 * Translates one of Android's profile/level pairs into the values the respective standard
	 * defines. Returns a quadruple of profile, level, tier and bit depth, or null when the pair
	 * is not one we can make sense of.
	 * The bit depth is zero for every codec whose profile already implies it. Only AV1 sets it,
	 * because there the bit depth is the only thing telling its Android profiles apart.
	 */
	private static final int[] TranslateProfileLevel(int InCodec, int InAndroidProfile, int InAndroidLevel)
	{
		switch(InCodec)
		{
			case VideoCodec_AVC:
			{
				// H.264 profile_idc
				int Profile;
				switch(InAndroidProfile)
				{
					case CodecProfileLevel.AVCProfileBaseline:				Profile = 66; break;
					case CodecProfileLevel.AVCProfileConstrainedBaseline:	Profile = 66; break;
					case CodecProfileLevel.AVCProfileMain:					Profile = 77; break;
					case CodecProfileLevel.AVCProfileExtended:				Profile = 88; break;
					case CodecProfileLevel.AVCProfileHigh:					Profile = 100; break;
					case CodecProfileLevel.AVCProfileConstrainedHigh:		Profile = 100; break;
					case CodecProfileLevel.AVCProfileHigh10:				Profile = 110; break;
					case CodecProfileLevel.AVCProfileHigh422:				Profile = 122; break;
					case CodecProfileLevel.AVCProfileHigh444:				Profile = 244; break;
					default: return null;
				}
				// H.264 level_idc, which is the level times 10.
				int Level;
				switch(InAndroidLevel)
				{
					case CodecProfileLevel.AVCLevel1:	Level = 10; break;
					case CodecProfileLevel.AVCLevel1b:	Level = 11; break;
					case CodecProfileLevel.AVCLevel11:	Level = 11; break;
					case CodecProfileLevel.AVCLevel12:	Level = 12; break;
					case CodecProfileLevel.AVCLevel13:	Level = 13; break;
					case CodecProfileLevel.AVCLevel2:	Level = 20; break;
					case CodecProfileLevel.AVCLevel21:	Level = 21; break;
					case CodecProfileLevel.AVCLevel22:	Level = 22; break;
					case CodecProfileLevel.AVCLevel3:	Level = 30; break;
					case CodecProfileLevel.AVCLevel31:	Level = 31; break;
					case CodecProfileLevel.AVCLevel32:	Level = 32; break;
					case CodecProfileLevel.AVCLevel4:	Level = 40; break;
					case CodecProfileLevel.AVCLevel41:	Level = 41; break;
					case CodecProfileLevel.AVCLevel42:	Level = 42; break;
					case CodecProfileLevel.AVCLevel5:	Level = 50; break;
					case CodecProfileLevel.AVCLevel51:	Level = 51; break;
					case CodecProfileLevel.AVCLevel52:	Level = 52; break;
					case CodecProfileLevel.AVCLevel6:	Level = 60; break;
					case CodecProfileLevel.AVCLevel61:	Level = 61; break;
					case CodecProfileLevel.AVCLevel62:	Level = 62; break;
					default: return null;
				}
				return new int[] { Profile, Level, 0, 0 };
			}

			case VideoCodec_HEVC:
			{
				// H.265 general_profile_idc
				int Profile;
				switch(InAndroidProfile)
				{
					case CodecProfileLevel.HEVCProfileMain:					Profile = 1; break;
					case CodecProfileLevel.HEVCProfileMain10:				Profile = 2; break;
					case CodecProfileLevel.HEVCProfileMain10HDR10:			Profile = 2; break;
					case CodecProfileLevel.HEVCProfileMain10HDR10Plus:		Profile = 2; break;
					case CodecProfileLevel.HEVCProfileMainStill:			Profile = 3; break;
					default: return null;
				}
				// H.265 general_level_idc, which is the level times 30. The tier is folded into
				// Android's level constants, so we get it out of the same switch.
				int Level;
				int Tier;
				switch(InAndroidLevel)
				{
					case CodecProfileLevel.HEVCMainTierLevel1:	Level = 30;  Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel1:	Level = 30;  Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel2:	Level = 60;  Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel2:	Level = 60;  Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel21:	Level = 63;  Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel21:	Level = 63;  Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel3:	Level = 90;  Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel3:	Level = 90;  Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel31:	Level = 93;  Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel31:	Level = 93;  Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel4:	Level = 120; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel4:	Level = 120; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel41:	Level = 123; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel41:	Level = 123; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel5:	Level = 150; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel5:	Level = 150; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel51:	Level = 153; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel51:	Level = 153; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel52:	Level = 156; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel52:	Level = 156; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel6:	Level = 180; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel6:	Level = 180; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel61:	Level = 183; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel61:	Level = 183; Tier = 1; break;
					case CodecProfileLevel.HEVCMainTierLevel62:	Level = 186; Tier = 0; break;
					case CodecProfileLevel.HEVCHighTierLevel62:	Level = 186; Tier = 1; break;
					default: return null;
				}
				return new int[] { Profile, Level, Tier, 0 };
			}

			case VideoCodec_VP8:
			{
				// VP8 has neither profiles nor levels in the sense the other codecs do. What
				// Android calls the profile is really the bitstream version, which is not part
				// of the format description we get handed, so there is nothing to gate on.
				return new int[] { -1, 0, 0, 0 };
			}

			case VideoCodec_VP9:
			{
				int Profile;
				switch(InAndroidProfile)
				{
					case CodecProfileLevel.VP9Profile0:				Profile = 0; break;
					case CodecProfileLevel.VP9Profile1:				Profile = 1; break;
					case CodecProfileLevel.VP9Profile2:				Profile = 2; break;
					case CodecProfileLevel.VP9Profile2HDR:			Profile = 2; break;
					case CodecProfileLevel.VP9Profile2HDR10Plus:	Profile = 2; break;
					case CodecProfileLevel.VP9Profile3:				Profile = 3; break;
					case CodecProfileLevel.VP9Profile3HDR:			Profile = 3; break;
					case CodecProfileLevel.VP9Profile3HDR10Plus:	Profile = 3; break;
					default: return null;
				}
				// VP9 levels are the level times 10, matching how they appear in a "vp09" codec string.
				int Level;
				switch(InAndroidLevel)
				{
					case CodecProfileLevel.VP9Level1:	Level = 10; break;
					case CodecProfileLevel.VP9Level11:	Level = 11; break;
					case CodecProfileLevel.VP9Level2:	Level = 20; break;
					case CodecProfileLevel.VP9Level21:	Level = 21; break;
					case CodecProfileLevel.VP9Level3:	Level = 30; break;
					case CodecProfileLevel.VP9Level31:	Level = 31; break;
					case CodecProfileLevel.VP9Level4:	Level = 40; break;
					case CodecProfileLevel.VP9Level41:	Level = 41; break;
					case CodecProfileLevel.VP9Level5:	Level = 50; break;
					case CodecProfileLevel.VP9Level51:	Level = 51; break;
					case CodecProfileLevel.VP9Level52:	Level = 52; break;
					case CodecProfileLevel.VP9Level6:	Level = 60; break;
					case CodecProfileLevel.VP9Level61:	Level = 61; break;
					case CodecProfileLevel.VP9Level62:	Level = 62; break;
					default: return null;
				}
				return new int[] { Profile, Level, 0, 0 };
			}

			case VideoCodec_AV1:
			{
				// All of Android's AV1 profiles are seq_profile 0 ("Main"). What tells them apart
				// is the bit depth and whether HDR metadata is handled, neither of which is part
				// of seq_profile, so we have to carry the bit depth along separately.
				// Note that there are no constants for seq_profile 1 ("High", 4:4:4) or 2
				// ("Professional", 4:2:2 and 12 bit), so a decoder cannot advertise those at all.
				int Profile;
				int BitDepth;
				switch(InAndroidProfile)
				{
					case CodecProfileLevel.AV1ProfileMain8:				Profile = 0; BitDepth =  8; break;
					case CodecProfileLevel.AV1ProfileMain10:			Profile = 0; BitDepth = 10; break;
					case CodecProfileLevel.AV1ProfileMain10HDR10:		Profile = 0; BitDepth = 10; break;
					case CodecProfileLevel.AV1ProfileMain10HDR10Plus:	Profile = 0; BitDepth = 10; break;
					default: return null;
				}
				// seq_level_idx, which is what an "av01" codec string carries as well. Android's
				// level constants are single bits in the order the levels are defined in, so
				// AV1Level2 is seq_level_idx 0. There are no separate constants per tier, so the
				// tier a decoder supports is not something we get to know.
				int Level;
				switch(InAndroidLevel)
				{
					case CodecProfileLevel.AV1Level2:	Level =  0; break;
					case CodecProfileLevel.AV1Level21:	Level =  1; break;
					case CodecProfileLevel.AV1Level22:	Level =  2; break;
					case CodecProfileLevel.AV1Level23:	Level =  3; break;
					case CodecProfileLevel.AV1Level3:	Level =  4; break;
					case CodecProfileLevel.AV1Level31:	Level =  5; break;
					case CodecProfileLevel.AV1Level32:	Level =  6; break;
					case CodecProfileLevel.AV1Level33:	Level =  7; break;
					case CodecProfileLevel.AV1Level4:	Level =  8; break;
					case CodecProfileLevel.AV1Level41:	Level =  9; break;
					case CodecProfileLevel.AV1Level42:	Level = 10; break;
					case CodecProfileLevel.AV1Level43:	Level = 11; break;
					case CodecProfileLevel.AV1Level5:	Level = 12; break;
					case CodecProfileLevel.AV1Level51:	Level = 13; break;
					case CodecProfileLevel.AV1Level52:	Level = 14; break;
					case CodecProfileLevel.AV1Level53:	Level = 15; break;
					case CodecProfileLevel.AV1Level6:	Level = 16; break;
					case CodecProfileLevel.AV1Level61:	Level = 17; break;
					case CodecProfileLevel.AV1Level62:	Level = 18; break;
					case CodecProfileLevel.AV1Level63:	Level = 19; break;
					case CodecProfileLevel.AV1Level7:	Level = 20; break;
					case CodecProfileLevel.AV1Level71:	Level = 21; break;
					case CodecProfileLevel.AV1Level72:	Level = 22; break;
					case CodecProfileLevel.AV1Level73:	Level = 23; break;
					default: return null;
				}
				return new int[] { Profile, Level, 0, BitDepth };
			}

			default:
				return null;
		}
	}


	/**
	 * Returns the capabilities of every supported codec, indexed by the VideoCodec_* constants.
	 * Entries that are not available have bIsAvailable set to false. Never returns null.
	 */
	public static synchronized FCodecCapabilities[] GetAllCapabilities()
	{
		Initialize();
		return CodecCapabilities;
	}


	/**
	 * Returns the decoder that was selected for the given codec, or null when this device has
	 * no decoder for it.
	 */
	public static synchronized FCodecInformation GetCodecInformation(int InCodec)
	{
		Initialize();
		return InCodec > VideoCodec_Undefined && InCodec < VideoCodec_Num ? CodecInformations[InCodec] : null;
	}
}
