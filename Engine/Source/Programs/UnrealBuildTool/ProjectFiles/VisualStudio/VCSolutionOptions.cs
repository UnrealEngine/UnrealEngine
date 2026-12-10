// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using FILETIME = System.Runtime.InteropServices.ComTypes.FILETIME;
using STATSTG = System.Runtime.InteropServices.ComTypes.STATSTG;

namespace UnrealBuildTool
{
	class VCBinarySetting
	{
		public enum ValueType
		{
			Bool = 3,
			String = 8,
		}

		public string Name;
		public ValueType Type;
		public bool BoolValue;
		public string? StringValue;

		public VCBinarySetting(string name)
		{
			Name = name;
		}

		public VCBinarySetting(string inName, bool inValue)
		{
			Name = inName;
			Type = ValueType.Bool;
			BoolValue = inValue;
		}

		public VCBinarySetting(string inName, string inValue)
		{
			Name = inName;
			Type = ValueType.String;
			StringValue = inValue;
		}

		public static VCBinarySetting Read(BinaryReader reader)
		{
			// Read the key
			string name = new string(reader.ReadChars(reader.ReadInt32())).TrimEnd('\0');

			VCBinarySetting setting = new(name);

			// Read an equals sign
			if (reader.ReadChar() != '=')
			{
				throw new InvalidDataException("Expected equals symbol");
			}

			// Read the value
			setting.Type = (ValueType)reader.ReadUInt16();
			if (setting.Type == ValueType.Bool)
			{
				setting.BoolValue = (reader.ReadUInt32() != 0);
			}
			else if (setting.Type == ValueType.String)
			{
				setting.StringValue = new string(reader.ReadChars(reader.ReadInt32()));
			}
			else
			{
				throw new InvalidDataException("Unknown value type");
			}

			// Read a semicolon
			if (reader.ReadChar() != ';')
			{
				throw new InvalidDataException("Expected semicolon");
			}

			return setting;
		}

		public void Write(BinaryWriter writer)
		{
			// Write the name
			writer.Write(Name.Length + 1);
			writer.Write(Name.ToCharArray());
			writer.Write('\0');

			// Write an equals sign
			writer.Write('=');

			// Write the value type
			writer.Write((ushort)Type);
			if (Type == ValueType.Bool)
			{
				writer.Write(BoolValue ? (uint)0xffff0000 : 0);
			}
			else if (Type == ValueType.String)
			{
				writer.Write(StringValue!.Length);
				writer.Write(StringValue.ToCharArray());
			}
			else
			{
				throw new InvalidDataException("Unknown value type");
			}

			// Write a semicolon
			writer.Write(';');
		}

		public override string ToString()
		{
			switch (Type)
			{
				case ValueType.Bool:
					return String.Format("{0} = {1}", Name, BoolValue);
				case ValueType.String:
					return String.Format("{0} = {1}", Name, StringValue);
			}
			return String.Format("{0} = ???", Name);
		}
	}

	[SupportedOSPlatform("windows")]
	class VCOleContainer
	{
		[Flags]
		enum STGC : int
		{
			Default = 0,
			Overwrite = 1,
			OnlyIfCurrent = 2,
			DangerouslyCommitMerelyToDiskCache = 4,
			Consolidate = 8,
		}

#pragma warning disable CA1069 // Enums should not have duplicate values - must match https://learn.microsoft.com/en-us/windows/win32/stg/stgm-constants
		[Flags]
		public enum STGM : int
		{
			Direct = 0x00000000,
			Transacted = 0x00010000,
			Simple = 0x08000000,
			Read = 0x00000000,
			Write = 0x00000001,
			ReadWrite = 0x00000002,
			ShareDenyNone = 0x00000040,
			ShareDenyRead = 0x00000030,
			ShareDenyWrite = 0x00000020,
			ShareExclusive = 0x00000010,
			Priority = 0x00040000,
			DeleteOnRelease = 0x04000000,
			NoScratch = 0x00100000,
			Create = 0x00001000,
			Convert = 0x00020000,
			FailIfThere = 0x00000000,
			NoSnapshot = 0x00200000,
			DirectSWMR = 0x00400000,
		}
#pragma warning restore CA1069

#pragma warning disable SA1305 // The parameter names match the IStream declaration in the Windows headers
		[ComImport, Guid("0000000c-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
		interface IOleStream
		{
			void Read([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] byte[] pv, uint cb, out uint pcbRead);
			void Write([MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] byte[] pv, uint cb, out uint pcbWritten);
			void Seek(long dlibMove, uint dwOrigin, out long plibNewPosition);
			void SetSize(long libNewSize);
			void CopyTo(IOleStream pstm, long cb, out long pcbRead, out long pcbWritten);
			void Commit(STGC grfCommitFlags);
			void Revert();
			void LockRegion(long libOffset, long cb, uint dwLockType);
			void UnlockRegion(long libOffset, long cb, uint dwLockType);
			void Stat(out STATSTG pstatstg, uint grfStatFlag);
			void Clone(out IOleStream ppstm);
		}
#pragma warning restore SA1305

		[ComImport, Guid("0000000b-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
		interface IOleStorage
		{
			void CreateStream(string pwcsName, STGM grfMode, uint reserved1, uint reserved2, out IOleStream ppstm);
			void OpenStream(string pwcsName, IntPtr reserved1, STGM grfMode, uint reserved2, out IOleStream ppstm);
			void CreateStorage(string pwcsName, STGM grfMode, uint reserved1, uint reserved2, out IOleStorage ppstg);
			void OpenStorage(string pwcsName, IOleStorage pstgPriority, uint grfMode, IntPtr snbExclude, uint reserved, out IOleStorage ppstg);
			void CopyTo(uint ciidExclude, Guid rgiidExclude, IntPtr snbExclude, IOleStorage pstgDest);
			void MoveElementTo(string pwcsName, IOleStorage pstgDest, string pwcsNewName, uint grfFlags);
			void Commit(STGC grfCommitFlags);
			void Revert();
			void EnumElements(uint reserved1, IntPtr reserved2, uint reserved3, out IOleEnumSTATSTG ppenum);
			void DestroyElement(string pwcsName);
			void RenameElement(string pwcsOldName, string pwcsNewName);
			void SetElementTimes(string pwcsName, FILETIME pctime, FILETIME patime, FILETIME pmtime);
			void SetClass(Guid clsid);
			void SetStateBits(uint grfStateBits, uint grfMask);
			void Stat(out STATSTG pstatstg, uint grfStatFlag);
		}

		[ComImport, Guid("0000000d-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
		interface IOleEnumSTATSTG
		{
			void Next(uint celt, [Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 0)] STATSTG[] rgelt, out uint pceltFetched);
			void RemoteNext(uint celt, [Out, MarshalAs(UnmanagedType.LPArray)] STATSTG[] rgelt, out uint pceltFetched);
			void Skip(out uint celt);
			void Reset();
			void Clone(out IOleEnumSTATSTG ppenum);
		}

		[DllImport("ole32.dll")]
		static extern int StgCreateDocfile([MarshalAs(UnmanagedType.LPWStr)] string pwcsName, STGM grfMode, uint reserved, out IOleStorage ppstgOpen);

		[DllImport("ole32.dll")]
		static extern int StgOpenStorage([MarshalAs(UnmanagedType.LPWStr)] string pwcsName, IOleStorage? pstgPriority, STGM grfMode, IntPtr snbExclude, uint reserved, out IOleStorage ppstgOpen);

		public List<KeyValuePair<string, byte[]>> Sections = [];

		public VCOleContainer()
		{
		}

		public VCOleContainer(string inputFileName)
		{
			int hresult = StgOpenStorage(inputFileName, null, STGM.Direct | STGM.Read | STGM.ShareExclusive, IntPtr.Zero, 0, out IOleStorage? storage);
			if (hresult != 0)
			{
				throw new COMException("Call to StgOpenStorage failed", hresult);
			}

			try
			{
				IOleEnumSTATSTG? enumerator = null;
				storage.EnumElements(0, IntPtr.Zero, 0, out enumerator);
				try
				{
					uint fetched;
					STATSTG[] stats = new STATSTG[200];
					enumerator.Next((uint)stats.Length, stats, out fetched);

					for (uint idx = 0; idx < fetched; idx++)
					{
						IOleStream oleStream;
						storage.OpenStream(stats[idx].pwcsName, IntPtr.Zero, STGM.Read | STGM.ShareExclusive, 0, out oleStream);
						try
						{
							uint sizeRead;
							byte[] buffer = new byte[stats[idx].cbSize];
							oleStream.Read(buffer, (uint)stats[idx].cbSize, out sizeRead);
							Sections.Add(new KeyValuePair<string, byte[]>(stats[idx].pwcsName, buffer));
						}
						finally
						{
							Marshal.ReleaseComObject(oleStream);
						}
					}
				}
				finally
				{
					Marshal.ReleaseComObject(enumerator);
				}
			}
			finally
			{
				Marshal.ReleaseComObject(storage);
			}
		}

		public void Write(string outputFileName)
		{
			int hresult = StgCreateDocfile(outputFileName, STGM.Direct | STGM.Create | STGM.Write | STGM.ShareExclusive, 0, out IOleStorage? oleStorage);
			if (hresult != 0)
			{
				throw new COMException("Call to StgCreateDocfile failed", hresult);
			}

			try
			{
				foreach (KeyValuePair<string, byte[]> section in Sections)
				{
					IOleStream? oleStream = null;
					oleStorage.CreateStream(section.Key, STGM.Write | STGM.ShareExclusive, 0, 0, out oleStream);
					try
					{
						uint written;
						oleStream.Write(section.Value, (uint)section.Value.Length, out written);
						oleStream.Commit(STGC.Overwrite);
					}
					finally
					{
						Marshal.ReleaseComObject(oleStream);
					}
				}
			}
			finally
			{
				Marshal.ReleaseComObject(oleStorage);
			}
		}

		int FindIndex(string name)
		{
			return Sections.FindIndex(x => x.Key == name);
		}

		public void SetSection(string name, byte[] data)
		{
			int idx = FindIndex(name);
			if (idx == -1)
			{
				Sections.Add(new KeyValuePair<string, byte[]>(name, data));
			}
			else
			{
				Sections[idx] = new KeyValuePair<string, byte[]>(name, data);
			}
		}

		public byte[] GetSection(string name)
		{
			byte[]? data;
			if (!TryGetSection(name, out data))
			{
				throw new KeyNotFoundException();
			}
			return data;
		}

		public bool TryGetSection(string name, [NotNullWhen(true)] out byte[]? data)
		{
			int idx = FindIndex(name);
			if (idx == -1)
			{
				data = null;
				return false;
			}
			else
			{
				data = Sections[idx].Value;
				return true;
			}
		}
	}

	class VCSolutionExplorerState
	{
		const string EpilogueGuid = "00000000-0000-0000-0000-000000000000";

		public List<Tuple<string, string[]>> OpenProjects = [];
		public List<Tuple<string, string[]>> SelectedProjects = [];

		public VCSolutionExplorerState()
		{
		}

		public void Read(Stream inputStream, VCProjectFileFormat format)
		{
			using BinaryReader reader = new(inputStream, Encoding.Unicode, leaveOpen: true);
			ReadOpenProjects(reader, format);
			ReadSelectedProjects(reader);
			ReadEpilogue(reader);
		}

		public void Write(Stream outputStream, VCProjectFileFormat format)
		{
			using BinaryWriter writer = new(outputStream, Encoding.Unicode, leaveOpen: true);
			WriteOpenProjects(writer, format);
			WriteSelectedProjects(writer);
			WriteEpilogue(writer);
		}

		void ReadOpenProjects(BinaryReader reader, VCProjectFileFormat format)
		{
			long openFoldersEnd = reader.BaseStream.Position + reader.ReadInt32();

			if (format >= VCProjectFileFormat.VisualStudio2022)
			{
				int header1 = reader.ReadInt32();
				/*int Header2 =*/
				reader.ReadInt32();
				/*int Header3 =*/
				reader.ReadByte();
				if (header1 != 15)
				{
					throw new BuildException("Unexpected data in open projects section");
				}
			}
			else
			{
				throw new BuildException("Unexpected VCProjectFileFormat {0}", format);
			}

			int numProjects = reader.ReadInt16();
			for (int projectIdx = 0; projectIdx < numProjects; projectIdx++)
			{
				string projectName = ReadString(reader);

				string[] folders = new string[reader.ReadInt16()];
				for (int folderIdx = 0; folderIdx < folders.Length; folderIdx++)
				{
					folders[folderIdx] = ReadString(reader);
				}

				OpenProjects.Add(new Tuple<string, string[]>(projectName, folders));
			}

			Debug.Assert(reader.BaseStream.Position == openFoldersEnd);
		}

		void WriteOpenProjects(BinaryWriter writer, VCProjectFileFormat format)
		{
			if (format >= VCProjectFileFormat.VisualStudio2022)
			{
				writer.Write(4 + (4 + 4 + 1) + 2 + OpenProjects.Sum(x => GetStringSize(x.Item1) + 2 + x.Item2.Sum(y => GetStringSize(y))));
				writer.Write(15);
				writer.Write(65536);
				writer.Write((byte)0);
			}
			else
			{
				throw new BuildException("Unexpected VCProjectFileFormat {0}", format);
			}
			writer.Write((short)OpenProjects.Count);
			foreach (Tuple<string, string[]> openProject in OpenProjects)
			{
				WriteString(writer, openProject.Item1);
				writer.Write((short)openProject.Item2.Length);
				foreach (string openFolder in openProject.Item2)
				{
					WriteString(writer, openFolder);
				}
			}
		}

		void ReadSelectedProjects(BinaryReader reader)
		{
			long selectedProjectsEnd = reader.BaseStream.Position + reader.ReadInt32();
			if (reader.ReadInt32() != 1)
			{
				throw new Exception("Unexpected data in selected projects section");
			}

			int numProjects = reader.ReadInt32();
			for (int projectIdx = 0; projectIdx < numProjects; projectIdx++)
			{
				string projectName = ReadString(reader);

				string[] items = new string[reader.ReadInt32()];
				for (int itemIdx = 0; itemIdx < items.Length; itemIdx++)
				{
					items[itemIdx] = ReadString(reader);
				}

				SelectedProjects.Add(new Tuple<string, string[]>(projectName, items));
			}

			Debug.Assert(reader.BaseStream.Position == selectedProjectsEnd);
		}

		void WriteSelectedProjects(BinaryWriter writer)
		{
			writer.Write(4 + 4 + 4 + SelectedProjects.Sum(x => GetStringSize(x.Item1) + 4 + x.Item2.Sum(y => GetStringSize(y))));
			writer.Write(1);
			writer.Write(SelectedProjects.Count);
			foreach (Tuple<string, string[]> selectedProject in SelectedProjects)
			{
				WriteString(writer, selectedProject.Item1);
				writer.Write(selectedProject.Item2.Length);
				foreach (string selectedItem in selectedProject.Item2)
				{
					WriteString(writer, selectedItem);
				}
			}
		}

		private static void ReadEpilogue(BinaryReader reader)
		{
			long epilogueEnd = reader.BaseStream.Position + reader.ReadInt32();
			if (reader.ReadInt32() != 1 || ReadString(reader) != EpilogueGuid || reader.ReadInt32() != 0)
			{
				throw new Exception("Unexpected data in epilogue");
			}
			Debug.Assert(reader.BaseStream.Position == epilogueEnd);
		}

		private static void WriteEpilogue(BinaryWriter writer)
		{
			writer.Write(4 + 4 + GetStringSize(EpilogueGuid) + 4);
			writer.Write(1);
			WriteString(writer, EpilogueGuid);
			writer.Write(0);
		}

		private static string ReadString(BinaryReader reader)
		{
			// Read the number of bytes
			int numBytes = reader.ReadByte();
			for (int shift = 7; (numBytes & (1 << shift)) != 0; shift += 7)
			{
				numBytes &= (1 << shift) - 1;
				numBytes |= reader.ReadByte() << shift;
			}

			// Read the characters
			return new string(reader.ReadChars(numBytes / 2));
		}

		private static void WriteString(BinaryWriter writer, string text)
		{
			// Write the number of bytes in the string, encoded as a sequence of 7-bit values with the top bit set on all but the last
			int numBytes = text.Length * 2;
			while (numBytes >= 128)
			{
				writer.Write((byte)((numBytes & 127) | 128));
				numBytes >>= 7;
			}
			writer.Write((byte)numBytes);

			// Write the characters
			writer.Write(text.ToCharArray());
		}

		private static int GetStringSize(string text)
		{
			int size = 1 + (text.Length * 2);
			for (int length = text.Length; length > 127; length >>= 7)
			{
				size++;
			}
			return size;
		}
	}

	[SupportedOSPlatform("windows")]
	class VCSolutionOptions : VCOleContainer
	{
		readonly VCProjectFileFormat _format;

		public VCSolutionOptions(VCProjectFileFormat format)
		{
			_format = format;
		}

		public VCSolutionOptions(string fileName, VCProjectFileFormat format)
			: base(fileName)
		{
			_format = format;
		}

		public IEnumerable<VCBinarySetting> GetConfiguration()
		{
			byte[]? data;
			if (TryGetSection("SolutionConfiguration", out data))
			{
				using (MemoryStream inputStream = new(data, false))
				{
					using BinaryReader reader = new(inputStream, Encoding.Unicode, leaveOpen: true);
					while (inputStream.Position < inputStream.Length)
					{
						yield return VCBinarySetting.Read(reader);
					}
				}
			}
		}

		public void SetConfiguration(IEnumerable<VCBinarySetting> settings)
		{
			using (MemoryStream outputStream = new())
			{
				using BinaryWriter writer = new(outputStream, Encoding.Unicode, leaveOpen: true);
				foreach (VCBinarySetting setting in settings)
				{
					setting.Write(writer);
				}
				SetSection("SolutionConfiguration", outputStream.ToArray());
			}
		}

		public VCSolutionExplorerState? GetExplorerState()
		{
			byte[]? data;
			if (TryGetSection("ProjExplorerState", out data))
			{
				VCSolutionExplorerState state = new();
				state.Read(new MemoryStream(data, false), _format);
				return state;
			}
			return null;
		}

		public void SetExplorerState(VCSolutionExplorerState state)
		{
			using (MemoryStream outputStream = new())
			{
				state.Write(outputStream, _format);
				SetSection("ProjExplorerState", outputStream.ToArray());
			}
		}
	}
}
