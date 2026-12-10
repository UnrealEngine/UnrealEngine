// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Drawing;
using System.Globalization;
using System.Xml;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// A single "node" in a directed graph
	/// </summary>
	class GraphNode
	{
		public string Label;
		public Color Color;
		public float Size;
		public Dictionary<string, object> Attributes = new(StringComparer.InvariantCultureIgnoreCase);

		public GraphNode(string label, float size = 1.0f)
			: this(label, Color.Black, size)
		{
		}

		public GraphNode(string label, Color color, float size = 1.0f)
		{
			Label = label;
			Color = color;
			Size = size;
		}
	}

	/// <summary>
	/// Describes an edge in the directed graph
	/// </summary>
	class GraphEdge
	{
		public GraphNode Source;
		public GraphNode Target;
		public double Weight = 1.0f;
		public Color Color = Color.FromArgb(64, 0, 0, 0);
		public float Thickness = 0.1f;

		public GraphEdge(GraphNode source, GraphNode target)
		{
			Source = source;
			Target = target;
		}
	}

	static class GraphVisualization
	{
		/// <summary>
		/// Attribute for a graph node
		/// </summary>
		class GraphAttribute
		{
			/// Gexf ID for this attribute
			public int Id;

			/// Name of the attribute
			public string Name;

			/// Gexf type name
			public string TypeName;

			public GraphAttribute(int id, string name, string typeName)
			{
				Id = id;
				Name = name;
				TypeName = typeName;
			}
		}

		/// <summary>
		/// Writes a GEXF graph file for the specified graph nodes and edges
		/// </summary>
		/// <param name="filename">The file name to write</param>
		/// <param name="description">The description to include in the graph file's metadata</param>
		/// <param name="graphNodes">List of all graph nodes.  Index order is important and must match with the individual node Id members!</param>
		/// <param name="graphEdges">List of all graph edges.  Index order is important and must match with the individual edge Id members!</param>
		public static void WriteGraphFile(FileReference filename, string description, List<GraphNode> graphNodes, List<GraphEdge> graphEdges)
		{
			CultureInfo originalCulture = CultureInfo.CurrentCulture;

			try
			{
				// export graph using invariant culture so "." is used as a decimal separator
				CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;

				XmlWriterSettings settings = new();
				settings.Indent = true;
				settings.IndentChars = "    ";

				// Figure out all of the custom attribute types we're dealing with
				Dictionary<string, GraphAttribute> allAttributes = new(StringComparer.InvariantCultureIgnoreCase);
				foreach (GraphNode graphNode in graphNodes)
				{
					foreach ((string attributeName, object attributeValue) in graphNode.Attributes)
					{
						string attributeType = GetAttributeType(attributeValue);

						GraphAttribute? attribute;
						if (!allAttributes.TryGetValue(attributeName, out attribute))
						{
							allAttributes[attributeName] = new GraphAttribute(allAttributes.Count, attributeName, attributeType);
						}
						else if (!attribute.TypeName.Equals(attributeType, StringComparison.Ordinal))
						{
							throw new InvalidOperationException("Multiple graph nodes with the same attribute name but different types encountered!");
						}
					}
				}

				using (XmlWriter writer = XmlWriter.Create(filename.FullName, settings))
				{
					// NOTE: The GEXF XML format is defined here:  http://gexf.net/1.2draft/gexf-12draft-primer.pdf

					string gexfNamespace = "http://www.gexf.net/1.2-draft";
					string schemaNamespace = "http://www.w3.org/2001/XMLSchema-instance";
					string vizNamespace = "http://www.gexf.net/1.2draft/viz";

					writer.WriteStartElement("gexf", gexfNamespace);
					writer.WriteAttributeString("xmlns", "xsi", null, schemaNamespace);
					writer.WriteAttributeString("schemaLocation", schemaNamespace, "http://www.gexf.net/1.2draft http://www.gexf.net/1.2draft/gexf.xsd");
					writer.WriteAttributeString("xmlns", "viz", null, vizNamespace);
					writer.WriteAttributeString("version", "1.2");

					writer.WriteStartElement("meta");
					{
						writer.WriteAttributeString("creator", "UnrealBuildTool");
						writer.WriteAttributeString("description", description);
					}
					writer.WriteEndElement();   // meta

					Dictionary<GraphNode, int> nodeToId = [];
					{
						writer.WriteStartElement("graph");
						{
							writer.WriteAttributeString("mode", "static");
							writer.WriteAttributeString("defaultedgetype", "directed");

							if (allAttributes.Count > 0)
							{
								writer.WriteStartElement("attributes");
								{
									// @todo: Add support for edge attributes, not just node attributes
									writer.WriteAttributeString("class", "node");   // Node attributes, not edges!

									foreach (GraphAttribute attribute in allAttributes.Values)
									{
										writer.WriteStartElement("attribute");
										{
											writer.WriteAttributeString("id", attribute.Id.ToString());
											writer.WriteAttributeString("title", attribute.Name);
											writer.WriteAttributeString("type", attribute.TypeName);
										}
										writer.WriteEndElement();   // attribute
									}

									// @todo: Add support for attribute type default values
								}
								writer.WriteEndElement();   // attributes

							}

							writer.WriteStartElement("nodes");
							{
								foreach (GraphNode graphNode in graphNodes)
								{
									writer.WriteStartElement("node");
									{
										int id = GetNodeId(graphNode, nodeToId);
										writer.WriteAttributeString("id", id.ToString());
										writer.WriteAttributeString("label", graphNode.Label);

										writer.WriteStartElement("color", vizNamespace);
										{
											writer.WriteAttributeString("r", graphNode.Color.R.ToString());
											writer.WriteAttributeString("g", graphNode.Color.G.ToString());
											writer.WriteAttributeString("b", graphNode.Color.B.ToString());
											writer.WriteAttributeString("a", (graphNode.Color.A / 255.0f).ToString());
										}
										writer.WriteEndElement();   // viz:color

										writer.WriteStartElement("size", vizNamespace);
										{
											writer.WriteAttributeString("value", graphNode.Size.ToString());
										}
										writer.WriteEndElement();   // viz:size

										writer.WriteStartElement("shape", vizNamespace);
										{
											// NOTE: Valid shapes are:  disc, square, triangle, diamond, image
											writer.WriteAttributeString("value", "disc");
										}
										writer.WriteEndElement();   // viz:shape

										if (graphNode.Attributes.Count > 0)
										{
											writer.WriteStartElement("attvalues");
											{
												foreach (KeyValuePair<string, object> attributeHashEntry in graphNode.Attributes)
												{
													string attributeName = attributeHashEntry.Key;
													object attributeValue = attributeHashEntry.Value;

													GraphAttribute attribute = allAttributes[attributeName];

													writer.WriteStartElement("attvalue");
													{
														writer.WriteAttributeString("for", attribute.Id.ToString());
														writer.WriteAttributeString("value", attributeValue.ToString());
													}
													writer.WriteEndElement();
												}
											}
											writer.WriteEndElement();   // attvalues
										}
									}
									writer.WriteEndElement();   // node
								}
							}
							writer.WriteEndElement();   // nodes

							writer.WriteStartElement("edges");
							{
								for (int edgeId = 0; edgeId < graphEdges.Count; edgeId++)
								{
									GraphEdge graphEdge = graphEdges[edgeId];
									writer.WriteStartElement("edge");
									{
										writer.WriteAttributeString("id", edgeId.ToString());
										writer.WriteAttributeString("source", GetNodeId(graphEdge.Source, nodeToId).ToString());
										writer.WriteAttributeString("target", GetNodeId(graphEdge.Target, nodeToId).ToString());
										writer.WriteAttributeString("weight", graphEdge.Weight.ToString());

										writer.WriteStartElement("color", vizNamespace);
										{
											writer.WriteAttributeString("r", graphEdge.Color.R.ToString());
											writer.WriteAttributeString("g", graphEdge.Color.G.ToString());
											writer.WriteAttributeString("b", graphEdge.Color.B.ToString());
											writer.WriteAttributeString("a", (graphEdge.Color.A / 255.0f).ToString());
										}
										writer.WriteEndElement();   // viz:color

										writer.WriteStartElement("thickness", vizNamespace);
										{
											writer.WriteAttributeString("value", graphEdge.Thickness.ToString());
										}
										writer.WriteEndElement();   // viz:thickness

										writer.WriteStartElement("shape", vizNamespace);
										{
											// NOTE: Valid shapes are:  solid, dotted, dashed, double
											writer.WriteAttributeString("value", "solid");
										}
										writer.WriteEndElement();   // viz:shape
									}
									writer.WriteEndElement();   // edge
								}
							}
							writer.WriteEndElement();   // nodes
						}

						writer.WriteEndElement();   // graph
					}
					writer.WriteEndElement();   // gexf

					writer.Flush();
				}
			}
			finally
			{
				CultureInfo.CurrentCulture = originalCulture;
			}
		}

		private static int GetNodeId(GraphNode node, Dictionary<GraphNode, int> nodeToId)
		{
			int id;
			if (!nodeToId.TryGetValue(node, out id))
			{
				id = nodeToId.Count;
				nodeToId.Add(node, id);
			}
			return id;
		}

		private static string GetAttributeType(object value)
		{
			string attributeTypeName;
			if (value.GetType() == typeof(int))
			{
				attributeTypeName = "integer";
			}
			else if (value.GetType() == typeof(float))
			{
				attributeTypeName = "float";
			}
			else if (value.GetType() == typeof(double))
			{
				attributeTypeName = "double";
			}
			else if (value.GetType() == typeof(string))
			{
				attributeTypeName = "string";
			}
			else if (value.GetType() == typeof(bool))
			{
				attributeTypeName = "boolean";
			}
			else
			{
				throw new InvalidOperationException("Unsupported attribute data type encountered on graph node!");
			}
			return attributeTypeName;
		}
	}
}
