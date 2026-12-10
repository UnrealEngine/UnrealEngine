// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml;

namespace UnrealBuildTool
{
	/// <summary>
	/// A helper class to handler modifying text based PList files 
	/// </summary>
	public class PListHelper
	{
		/// <summary>
		/// Helper for info plist
		/// </summary>
		public XmlDocument Doc { get; set; }

		bool _readOnly = false;

		/// <summary>
		/// Set read only
		/// </summary>
		public void SetReadOnly(bool nowReadOnly)
		{
			_readOnly = nowReadOnly;
		}

		/// <summary>
		/// constructor
		/// </summary>
		public PListHelper(string source)
		{
			Doc = new XmlDocument();
			Doc.XmlResolver = null;
			Doc.LoadXml(source);
		}

		/// <summary>
		/// Create plist from file
		/// </summary>
		public static PListHelper CreateFromFile(string filename)
		{
			byte[] rawPList = File.ReadAllBytes(filename);
			return new PListHelper(Encoding.UTF8.GetString(rawPList));
		}

		/// <summary>
		/// save the plist to file
		/// </summary>
		public void SaveToFile(string filename)
		{
			File.WriteAllText(filename, SaveToString(), Encoding.UTF8);
		}

		/// <summary>
		/// Constructor
		/// </summary>
		public PListHelper()
		{
			string emptyFileText =
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" +
				"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n" +
				"<plist version=\"1.0\">\n" +
				"<dict>\n" +
				"</dict>\n" +
				"</plist>\n";

			Doc = new XmlDocument();
			Doc.XmlResolver = null;
			Doc.LoadXml(emptyFileText);
		}

		/// <summary>
		/// Convert value to plist format
		/// </summary>
		public XmlElement? ConvertValueToPListFormat(object value)
		{
			XmlElement valueElement;

			if (value is string str)
			{
				valueElement = Doc.CreateElement("string");
				valueElement.InnerText = str;
			}
			else if (value is Dictionary<string, object> dict)
			{
				valueElement = Doc.CreateElement("dict");
				foreach (KeyValuePair<string, object> kvp in dict)
				{
					AddKeyValuePair(valueElement, kvp.Key, kvp.Value);
				}
			}
			else if (value is PListHelper)
			{
				PListHelper? plist = value as PListHelper;

				valueElement = Doc.CreateElement("dict");

				XmlNode? docElement = plist?.Doc?.DocumentElement;
				XmlNode? sourceDictionaryNode = docElement?.SelectSingleNode("/plist/dict");
				if (sourceDictionaryNode == null)
				{
					throw new InvalidDataException("The PListHelper object contains a document without a dictionary.");
				}

				foreach (XmlNode theirChild in sourceDictionaryNode)
				{
					valueElement.AppendChild(Doc.ImportNode(theirChild, true));
				}
			}
			else if (value is Array)
			{
				if (value is byte[])
				{
					valueElement = Doc.CreateElement("data");
					valueElement.InnerText = (value is byte[] byteArray) ? Convert.ToBase64String(byteArray) : String.Empty;
				}
				else
				{
					valueElement = Doc.CreateElement("array");
					if (value is Array array)
					{
						foreach (object? a in array)
						{
							XmlElement? childNode = ConvertValueToPListFormat(a);
							if (childNode != null)
							{
								valueElement.AppendChild(childNode);
							}
						}
					}
				}
			}
			else if (value is IList)
			{
				valueElement = Doc.CreateElement("array");
				if (value is IList list && valueElement != null)
				{
					foreach (object? a in list)
					{
						XmlElement? child = ConvertValueToPListFormat(a);
						if (child != null)
						{
							valueElement.AppendChild(child);
						}
					}
				}
			}
			else if (value is bool vbool)
			{
				valueElement = Doc.CreateElement(vbool ? "true" : "false");
			}
			else if (value is double vdouble)
			{
				valueElement = Doc.CreateElement("real");
				valueElement.InnerText = vdouble.ToString();
			}
			else if (value is long vlong)
			{
				valueElement = Doc.CreateElement("integer");
				valueElement.InnerText = vlong.ToString();
			}
			else if (value is int vint)
			{
				valueElement = Doc.CreateElement("integer");
				valueElement.InnerText = vint.ToString();
			}
			else
			{
				throw new InvalidDataException(String.Format("Object '{0}' is in an unknown type that cannot be converted to PList format", value));
			}

			return valueElement;
		}

		/// <summary>
		/// Add key value pair
		/// </summary>
		public void AddKeyValuePair(XmlNode dictRoot, string keyName, object value)
		{
			if (_readOnly)
			{
				throw new AccessViolationException("PList has been set to read only and may not be modified");
			}

			XmlElement keyElement = Doc.CreateElement("key");
			keyElement.InnerText = keyName;

			dictRoot.AppendChild(keyElement);
			XmlElement? newChild = ConvertValueToPListFormat(value);
			if (newChild != null)
			{
				dictRoot.AppendChild(newChild);
			}
		}

		/// <summary>
		/// Add key value pair
		/// </summary>
		public void AddKeyValuePair(string keyName, object? value)
		{
			XmlNode? dictRoot = null;

			if (Doc.DocumentElement != null)
			{
				dictRoot = Doc.DocumentElement.SelectSingleNode("/plist/dict");
			}

			if (dictRoot != null)
			{
				XmlNode? childNode;
				if (value != null)
				{
					childNode = ConvertValueToPListFormat(value);
				}
				else
				{
					childNode = Doc.CreateElement("null");
				}

				if (childNode != null)
				{
					dictRoot.AppendChild(childNode);
				}

				if (value != null)
				{
					AddKeyValuePair(dictRoot, keyName, value);
				}
			}
		}

		/// <summary>
		/// Clones a dictionary from an existing .plist into a new one.  Root should point to the dict key in the source plist.
		/// </summary>
		public static PListHelper CloneDictionaryRootedAt(XmlNode root)
		{
			// Create a new empty dictionary
			PListHelper result = new();

			// Copy all of the entries in the source dictionary into the new one
			XmlNode? newDictRoot = result.Doc.DocumentElement?.SelectSingleNode("/plist/dict");
			if (newDictRoot != null)
			{
				foreach (XmlNode theirChild in root)
				{
					XmlNode? importedNode = result.Doc.ImportNode(theirChild, true);
					if (importedNode != null)
					{
						newDictRoot.AppendChild(importedNode);
					}
				}
			}

			return result;
		}

		/// <summary>
		/// Get String
		/// </summary>
		public bool GetString(string key, out string value)
		{
			string pathToValue = String.Format("/plist/dict/key[.='{0}']/following-sibling::string[1]", key);

			XmlNode? valueNode = Doc.DocumentElement?.SelectSingleNode(pathToValue);
			if (valueNode == null)
			{
				value = "";
				return false;
			}

			value = valueNode.InnerText ?? "";
			return true;
		}

		/// <summary>
		/// Get date
		/// </summary>
		public bool GetDate(string key, out string value)
		{
			string pathToValue = String.Format("/plist/dict/key[.='{0}']/following-sibling::date[1]", key);

			XmlNode? valueNode = Doc.DocumentElement?.SelectSingleNode(pathToValue);
			if (valueNode == null)
			{
				value = "";
				return false;
			}

			value = valueNode.InnerText;
			return true;
		}

		/// <summary>
		/// Get bool
		/// </summary>
		public bool GetBool(string key)
		{
			string pathToValue = String.Format("/plist/dict/key[.='{0}']/following-sibling::node()", key);

			XmlNode? valueNode = Doc.DocumentElement?.SelectSingleNode(pathToValue);
			if (valueNode == null)
			{
				return false;
			}

			return valueNode.Name == "true";
		}

		/// <summary>
		/// Process one node event
		/// </summary>
		public delegate void ProcessOneNodeEvent(XmlNode valueNode);

		/// <summary>
		/// Process the value for the key
		/// </summary>
		public void ProcessValueForKey(string key, string expectedValueType, ProcessOneNodeEvent valueHandler)
		{
			string pathToValue = String.Format("/plist/dict/key[.='{0}']/following-sibling::{1}[1]", key, expectedValueType);

			XmlNode? valueNode = Doc.DocumentElement?.SelectSingleNode(pathToValue);
			if (valueNode != null)
			{
				valueHandler(valueNode);
			}
		}

		/// <summary>
		/// Merge two plists together.  Whenever both have the same key, the value in the dominant source list wins.
		/// </summary>
		public void MergePlistIn(string dominantPlist)
		{
			if (_readOnly)
			{
				throw new AccessViolationException("PList has been set to read only and may not be modified");
			}

			XmlDocument dominant = new();
			dominant.XmlResolver = null;
			dominant.LoadXml(dominantPlist);

			XmlNode? dictionaryNode = Doc.DocumentElement?.SelectSingleNode("/plist/dict");
			if (dictionaryNode == null)
			{
				throw new InvalidOperationException("Invalid PList format: missing dictionary node");
			}

			// Merge any key-value pairs in the strong .plist into the weak .plist
			XmlNodeList? strongKeys = dominant.DocumentElement?.SelectNodes("/plist/dict/key");
			if (strongKeys != null)
			{
				foreach (XmlNode strongKeyNode in strongKeys)
				{
					string strongKey = strongKeyNode.InnerText;

					XmlNode? weakNode = Doc.DocumentElement?.SelectSingleNode($"/plist/dict/key[.='{strongKey}']");
					if (weakNode == null)
					{
						// Doesn't exist in dominant plist, inject key-value pair
						XmlNode? valueNode = strongKeyNode.NextSibling;
						if (valueNode != null)
						{
							dictionaryNode.AppendChild(Doc.ImportNode(strongKeyNode, true));
							dictionaryNode.AppendChild(Doc.ImportNode(valueNode, true));
						}
					}
					else
					{
						// Remove the existing value node from the weak file
						XmlNode? existingValueNode = weakNode.NextSibling;
						if (existingValueNode != null && existingValueNode.Name == "string")
						{
							weakNode.ParentNode?.RemoveChild(existingValueNode);

							// Insert a clone of the dominant value node
							XmlNode? dominantValueNode = strongKeyNode.NextSibling;
							if (dominantValueNode != null && dominantValueNode.Name == "string")
							{
								weakNode.ParentNode?.InsertAfter(Doc.ImportNode(dominantValueNode, true), weakNode);
							}
						}
					}
				}
			}
		}

		/// <summary>
		/// Returns each of the entries in the value tag of type array for a given key
		/// If the key is missing, an empty array is returned.
		/// Only entries of a given type within the array are returned.
		/// </summary>
		public List<string> GetArray(string key, string entryType)
		{
			List<string> result = [];

			ProcessValueForKey(key, "array",
				delegate(XmlNode valueNode)
				{
					foreach (XmlNode childNode in valueNode.ChildNodes)
					{
						if (entryType == childNode.Name)
						{
							string value = childNode.InnerText;
							result.Add(value);
						}
					}
				});

			return result;
		}

		/// <summary>
		/// Returns true if the key exists (and has a value) and false otherwise
		/// </summary>
		public bool HasKey(string keyName)
		{
			string pathToKey = String.Format("/plist/dict/key[.='{0}']", keyName);

			XmlNode? keyNode = Doc.DocumentElement?.SelectSingleNode(pathToKey);
			return (keyNode != null);
		}

		/// <summary>
		/// Remove the key value
		/// </summary>
		public void RemoveKeyValue(string keyName)
		{
			if (_readOnly)
			{
				throw new AccessViolationException("PList has been set to read only and may not be modified");
			}

			string pathToKey = String.Format("/plist/dict/key[.='{0}']", keyName);
			XmlNode? keyNode = Doc.DocumentElement?.SelectSingleNode(pathToKey);
			if (keyNode != null && keyNode.ParentNode != null)
			{
				XmlNode? valueNode = keyNode.NextSibling;
				//remove value
				if (valueNode != null)
				{
					valueNode.RemoveAll();
					valueNode.ParentNode?.RemoveChild(valueNode);
				}

				//remove key
				keyNode.RemoveAll();
				keyNode.ParentNode.RemoveChild(keyNode);
			}
		}

		/// <summary>
		/// Set the value for the key
		/// </summary>
		public void SetValueForKey(string keyName, object value)
		{
			if (_readOnly)
			{
				throw new AccessViolationException("PList has been set to read only and may not be modified");
			}

			XmlNode? dictionaryNode = Doc.DocumentElement?.SelectSingleNode("/plist/dict");

			string pathToKey = String.Format("/plist/dict/key[.='{0}']", keyName);
			XmlNode? keyNode = Doc.DocumentElement?.SelectSingleNode(pathToKey);

			XmlNode? valueNode = null;
			if (keyNode != null)
			{
				valueNode = keyNode.NextSibling;
			}

			if (valueNode == null)
			{
				keyNode = Doc.CreateNode(XmlNodeType.Element, "key", null);
				keyNode.InnerText = keyName;

				valueNode = ConvertValueToPListFormat(value);

				if (dictionaryNode != null && keyNode != null && valueNode != null)
				{
					dictionaryNode.AppendChild(keyNode);
					dictionaryNode.AppendChild(valueNode);
				}
			}
			else
			{
				// Remove the existing value and create a new one
				valueNode.ParentNode?.RemoveChild(valueNode);
				valueNode = ConvertValueToPListFormat(value);

				// Insert the value after the key
				keyNode?.ParentNode?.InsertAfter(valueNode!, keyNode);

			}
		}

		/// <summary>
		/// Set the string
		/// </summary>
		public void SetString(string key, string value)
		{
			SetValueForKey(key, value);
		}

		/// <summary>
		/// Save the string
		/// </summary>
		public string SaveToString()
		{
			// Convert the XML back to text in the same style as the original .plist
			StringBuilder textOut = new();

			// Work around the fact it outputs the wrong encoding by default (and set some other settings to get something similar to the input file)
			textOut.Append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
			XmlWriterSettings settings = new();
			settings.Indent = true;
			settings.IndentChars = "\t";
			settings.NewLineChars = "\n";
			settings.NewLineHandling = NewLineHandling.Replace;
			settings.OmitXmlDeclaration = true;

			// Work around the fact that it embeds an empty declaration list to the document type which codesign dislikes...
			// Replacing InternalSubset with null if it's empty.  The property is readonly, so we have to reconstruct it entirely
			Doc.ReplaceChild(Doc.CreateDocumentType(
					Doc.DocumentType!.Name,
					Doc.DocumentType!.PublicId,
					Doc.DocumentType!.SystemId,
					String.IsNullOrEmpty(Doc.DocumentType!.InternalSubset) ? null : Doc.DocumentType!.InternalSubset),
				Doc.DocumentType!);

			using (XmlWriter writer = XmlWriter.Create(textOut, settings))
			{
				Doc.Save(writer);
			}

			// Remove the space from any standalone XML elements because the iOS parser does not handle them
			return Regex.Replace(textOut.ToString(), @"<(?<tag>\S+) />", "<${tag}/>");
		}
	}
}