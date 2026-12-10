// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UbaBinaryReaderWriter.h"
#include "UbaFile.h"
#include "UbaPathUtils.h"
#include "UbaProcessStartInfo.h"

namespace uba
{
	class Config;

	struct ProcessStartInfoHolder : public ProcessStartInfo
	{
		ProcessStartInfoHolder() = default;

		ProcessStartInfoHolder(const ProcessStartInfo& si)
		{
			*(ProcessStartInfo*)this = si;

			StringBuffer<512> temp;
			FixPath(temp, ToView(si.workingDir), {});
			if (temp.count)
				temp.EnsureEndsWithSlash();
			workingDirStr = temp.data;
			workingDir = workingDirStr.c_str();

			applicationStr = si.application;
			application = applicationStr.c_str();

			argumentsStr = si.arguments;
			arguments = argumentsStr.c_str();

			if (si.description)
				descriptionStr = si.description;
			description = descriptionStr.c_str();

			logFileStr = si.logFile;
			logFile = logFileStr.c_str();

			breadcrumbsStr = si.breadcrumbs;
			breadcrumbs = breadcrumbsStr.c_str();

			overlayFilesStr = si.overlayFiles;
			overlayFiles = overlayFilesStr.c_str();

			overlayDirsStr = si.overlayDirs;
			overlayDirs = overlayDirsStr.c_str();
		}

		bool TryWrite(BinaryWriter& writer, StringView applicationOverride, u32 reserve)
		{
			StringView app = applicationOverride.count ? applicationOverride : StringView(applicationStr);
			BinaryWriter::PreparedLongString args(argumentsStr, 1000);
			u64 size = sizeof(u32) + 2 + 2 * sizeof(u64) + args.GetWriteSize();
			for (StringView str : { StringView(descriptionStr), app, StringView(workingDirStr), StringView(logFileStr) })
				size += GetStringWriteSize(str.data, str.count);
			if (size + reserve > writer.GetCapacityLeft())
				return false;

			writer.WriteString(descriptionStr);
			writer.WriteString(app);
			writer.WriteLongString(args);
			writer.WriteString(workingDirStr);
			writer.WriteString(logFileStr);
			// ignore breadcrumbs here
			writer.WriteU32(*(u32*)&weight);
			writer.WriteBool(trackInputs);
			writer.WriteBool(writeOutputFilesOnFail);
			writer.WriteU64(processReuseKey);
			writer.WriteU64(rootsHandle);
			return true;
		}

		void Read(BinaryReader& reader)
		{
			descriptionStr = reader.ReadString();
			applicationStr = reader.ReadString();
			argumentsStr = reader.ReadLongString();
			workingDirStr = reader.ReadString();
			logFileStr = reader.ReadString();
			// ignore breadcrumbs here

			Replace(applicationStr.data(), '/', PathSeparator); // TODO: Is this needed?

			u32 weight32 = reader.ReadU32();
			weight = *(float*)&weight32;
			
			trackInputs = reader.ReadBool();
			writeOutputFilesOnFail = reader.ReadBool();
			processReuseKey = reader.ReadU64();
			rootsHandle = reader.ReadU64();

			description = descriptionStr.c_str();
			application = applicationStr.c_str();
			arguments = argumentsStr.c_str();
			workingDir = workingDirStr.c_str();
			logFile = logFileStr.c_str();

			// The wire form was written by Write() from a Holder that had
			// already been Expanded on the host — do not re-wrap it here.
			expanded = true;
		}

		ProcessStartInfoHolder(const ProcessStartInfoHolder& o)
		{
			*this = o;
		}

		void operator=(const ProcessStartInfoHolder& o)
		{
			*(ProcessStartInfo*)this = o;

			workingDirStr = o.workingDirStr;
			workingDir = workingDirStr.c_str();
			applicationStr = o.applicationStr;
			application = applicationStr.c_str();
			argumentsStr = o.argumentsStr;
			arguments = argumentsStr.c_str();
			descriptionStr = o.descriptionStr;
			description = descriptionStr.c_str();
			logFileStr = o.logFileStr;
			logFile = logFileStr.c_str();
			breadcrumbsStr = o.breadcrumbsStr;
			breadcrumbs = breadcrumbsStr.c_str();
			overlayFilesStr = o.overlayFiles;
			overlayFiles = overlayFilesStr.c_str();
			overlayDirsStr = o.overlayDirs;
			overlayDirs = overlayDirsStr.c_str();

			weight = o.weight;
			// Propagate the "already-expanded" flag so callers that copy an
			// expanded Holder into a new one (ProcessImpl::Start does this via
			// m_startInfo = startInfo) don't trigger a second wrap on the same
			// command — the second wrap produces `-c "sh -c \"\\"...\""` which
			// ParseArguments can't re-tokenize correctly.
			expanded = o.expanded;
		}

		bool Expand();

		void Apply(const Config& config, const uba::tchar* configTable = TC(""));

		TString descriptionStr;
		TString applicationStr;
		TString argumentsStr;
		TString workingDirStr;
		TString logFileStr;
		TString breadcrumbsStr;
		TString overlayFilesStr;
		TString overlayDirsStr;
		float weight = 1.0f;

		bool InternalExpand(const tchar* firstArgBegin, const tchar* firstArgEnd);
	};
}
