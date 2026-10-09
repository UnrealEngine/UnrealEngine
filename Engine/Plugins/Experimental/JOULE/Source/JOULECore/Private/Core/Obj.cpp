// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Core/Obj.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"

#include <array>
#include <fstream>
#include <istream>
#include <sstream>
#include <stdexcept>

JOULE::FMesh JOULE::LoadObj(const std::string& Path)
{
	std::ifstream In(Path);
	if (!In)
	{
		throw std::runtime_error("cannot open OBJ: " + Path);
	}

	std::vector<std::array<double, 3>> Verts;
	std::vector<std::array<int32, 3>> Faces;
	std::string Line;

	std::istream& InStream = In;

	while (std::getline(InStream, Line))
	{
		if (Line.size() < 2)
		{
			continue;
		}

		std::istringstream Stream(Line);
		std::istream& StreamRef = Stream;
		std::string Tag;
		StreamRef >> Tag;

		if (Tag == "v")
		{
			double X;
			double Y;
			double Z;
			Stream >> X >> Y >> Z;

			Verts.push_back({X, Y, Z});
		}
		else if (Tag == "f")
		{
			std::vector<int32> CornerVerts;
			std::string Token;
			while (StreamRef >> Token)
			{
				const int32 ObjIndex = std::stoi(Token.substr(0, Token.find('/')));
				CornerVerts.push_back(ObjIndex > 0 ? ObjIndex - 1 : static_cast<int32>(Verts.size()) + ObjIndex);
			}

			for (size_t Corner = 2; Corner < CornerVerts.size(); ++Corner)
			{
				Faces.push_back({CornerVerts[0], CornerVerts[Corner - 1], CornerVerts[Corner]});
			}
		}
	}

	FMesh Mesh;
	Mesh.VRest.resize(Verts.size(), 3);

	for (size_t i = 0; i < Verts.size(); ++i)
	{
		Mesh.VRest.row(i) << Verts[i][0], Verts[i][1], Verts[i][2];
	}

	Mesh.F.resize(Faces.size(), 3);

	for (size_t i = 0; i < Faces.size(); ++i)
	{
		Mesh.F.row(i) << Faces[i][0], Faces[i][1], Faces[i][2];
	}

	Mesh.V = MatX::Zero(Mesh.NumVerts(), 2);
	Mesh.Origin.resize(Mesh.NumVerts());

	for (int32 i = 0; i < Mesh.NumVerts(); ++i)
	{
		Mesh.Origin(i) = i;
	}

	return Mesh;
}
