// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Xml;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Allows interrogating the contents of a .mobileprovision
	/// </summary>
	class MobileProvisionContents
	{
		/// <summary>
		/// The contents of the provision
		/// </summary>
		readonly XmlDocument _document;

		/// <summary>
		/// Map of key names to XML elements holding their values
		/// </summary>
		readonly Dictionary<string, XmlElement> _nameToValue = [];

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="document">XML file to create the mobile provision from. Call Read() to read from a signed file on disk.</param>
		public MobileProvisionContents(XmlDocument document)
		{
			_document = document;

			XmlNodeList? nodes = document.SelectNodes("/plist/dict/key");
			if (nodes != null)
			{
				foreach (XmlElement? keyElement in nodes)
				{
					if (keyElement == null)
					{
						continue;
					}

					XmlNode? valueNode = keyElement.NextSibling;
					while (valueNode != null)
					{
						XmlElement? valueElement = valueNode as XmlElement;
						if (valueElement != null)
						{
							_nameToValue[keyElement.InnerText] = valueElement;
							break;
						}
					}
				}
			}
		}

		/// <summary>
		/// Gets the unique id for this mobileprovision
		/// </summary>
		/// <returns>UUID for the provision</returns>
		public string GetUniqueId()
		{
			XmlElement? uniqueIdElement;
			if (!_nameToValue.TryGetValue("UUID", out uniqueIdElement))
			{
				throw new BuildException("Missing UUID in MobileProvision");
			}
			return uniqueIdElement.InnerText;
		}

		/// <summary>
		/// Reads a mobileprovision from a file on disk
		/// </summary>
		/// <param name="location">Path to the file</param>
		/// <returns>New mobile provision instance</returns>
		public static MobileProvisionContents Read(FileReference location)
		{
			XmlDocument document = ReadXml(location);
			return new MobileProvisionContents(document);
		}

		/// <summary>
		/// Reads the plist file inside a mobileprovision
		/// </summary>
		/// <param name="location">Path to the file</param>
		/// <returns>XML plist extracted from the mobile provision</returns>
		public static XmlDocument ReadXml(FileReference location)
		{
			// Provision data is stored as PKCS7-signed file in ASN.1 BER format
			using (BinaryReader reader = new(File.Open(location.FullName, FileMode.Open, FileAccess.Read)))
			{
				long length = reader.BaseStream.Length;
				while (reader.BaseStream.Position < length)
				{
					Asn.FieldInfo field = Asn.ReadField(reader);
					if (field.Tag == Asn.FieldTag.OBJECT_IDENTIFIER)
					{
						int[] identifier = Asn.ReadObjectIdentifier(reader, field.Length);
						if (Enumerable.SequenceEqual(identifier, Asn.ObjectIdentifier.Pkcs7_Data))
						{
							while (reader.BaseStream.Position < length)
							{
								Asn.FieldInfo nextField = Asn.ReadField(reader);
								if (nextField.Tag == Asn.FieldTag.OCTET_STRING)
								{
									byte[] data = reader.ReadBytes(nextField.Length);

									XmlDocument document = new();
									document.XmlResolver = null;
									document.Load(new MemoryStream(data));
									return document;
								}
								else
								{
									Asn.SkipValue(reader, nextField);
								}
							}
						}
					}
					else
					{
						Asn.SkipValue(reader, field);
					}
				}
				throw new BuildException("No PKCS7-Data section found in {0}", location);
			}
		}

		// return the outerXML of the node's value
		public string GetNodeXMLValueByName(string inValue)
		{
			XmlNodeList elemList = _document.GetElementsByTagName("key");
			for (int i = 0; i < elemList.Count; i++)
			{
				XmlNode? node = elemList[i];
				if (node != null && node.InnerXml.Equals(inValue, StringComparison.Ordinal))
				{
					XmlNode? valueNode = node.NextSibling;

					if (valueNode != null)
					{
						return valueNode.OuterXml;
					}
				}
			}
			return "";
		}

		// return the innerXML of the node's value
		public string GetNodeValueByName(string inValue)
		{
			XmlNodeList elemList = _document.GetElementsByTagName("key");
			for (int i = 0; i < elemList.Count; i++)
			{
				XmlNode? node = elemList[i];
				if (node != null && node.InnerXml.Equals(inValue, StringComparison.Ordinal))
				{
					XmlNode? valueNode = node.NextSibling;
					if (valueNode != null)
					{
						if (valueNode.Name.Equals("array", StringComparison.Ordinal))
						{
							XmlNode? firstChildNode = valueNode.FirstChild;
							if (firstChildNode != null)
							{
								return firstChildNode.InnerXml;
							}
						}
						else
						{
							return valueNode.InnerXml;
						}
					}
				}
			}
			return "";
		}
	}
}
