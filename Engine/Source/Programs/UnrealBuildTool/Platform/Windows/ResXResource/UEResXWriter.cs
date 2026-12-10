// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Xml;

namespace UnrealBuildTool
{
	/// <summary>
	/// Resource writer for VC app manifest generator
	/// </summary>
	public class UEResXWriter
	{
		/// <summary>
		/// Create a new resource writer at the given path
		/// </summary>
		public UEResXWriter(string inPath)
		{

			_filename = inPath;
			_document = new XmlDocument();
			_document.AppendChild(_document.CreateXmlDeclaration("1.0", "utf-8", null));
			_rootElement = _document.CreateElement("root");
			_document.AppendChild(_rootElement);

			_rootElement.AppendChild(CreateEntry("resmimetype", "text/microsoft-resx", null));
			_rootElement.AppendChild(CreateEntry("version", "2.0", null));
			_rootElement.AppendChild(CreateEntry("reader", typeof(UEResXReader).AssemblyQualifiedName!, null));
			_rootElement.AppendChild(CreateEntry("writer", typeof(UEResXWriter).AssemblyQualifiedName!, null));
		}

		/// <summary>
		/// Closes the writer
		/// </summary>
		public void Close()
		{
			_document.Save(_filename);
		}

		/// <summary>
		/// Add the given resource reference
		/// </summary>
		public void AddResource(string inName, string inValue)
		{
			_rootElement.AppendChild(CreateEntry(inName, inValue, "preserve"));
		}

		private XmlNode CreateEntry(string inName, string inValue, string? inSpace)
		{
			XmlElement value = _document.CreateElement("value");
			value.InnerText = inValue;

			XmlElement data = _document.CreateElement("data");

			{
				XmlAttribute attr = _document.CreateAttribute("name");
				attr.Value = inName;
				data.Attributes.Append(attr);
			}

			if (!System.String.IsNullOrEmpty(inSpace))
			{
				XmlAttribute attr = _document.CreateAttribute("xml:space");
				attr.Value = "preserve";
				data.Attributes.Append(attr);
			}

			data.AppendChild(value);

			return data;
		}

		private readonly string _filename;
		private readonly XmlDocument _document;
		private readonly XmlElement _rootElement;
	}
}
