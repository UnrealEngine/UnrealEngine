// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Core/Obj.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"

#include <array>
#include <fstream>
#include <iomanip>
#include <istream>
#include <sstream>
#include <stdexcept>

static constexpr int32 GObjPrecision = 9;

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

static void WriteOne(std::ofstream& Obj, const JOULE::FMesh& Mesh, int32 Index, int32& VertOffset, bool bUseUV)
{
	if (Mesh.NumVerts() == 0)
	{
		return;
	}

	const bool bUv = bUseUV && Mesh.V.rows() == Mesh.NumVerts() && Mesh.V.cols() == 2;

	Obj << "o object_" << Index << "\n";

	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		if (bUv)
		{
			Obj << "v " << Mesh.V(Vert, 0) << ' ' << Mesh.V(Vert, 1) << " 0\n";
		}
		else
		{
			Obj << "v " << Mesh.VRest(Vert, 0) << ' ' << Mesh.VRest(Vert, 1) << ' ' << Mesh.VRest(Vert, 2) << "\n";
		}
	}

	for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
	{
		Obj << "f " << (Mesh.F(Tri, 0) + 1 + VertOffset) << ' ' << (Mesh.F(Tri, 1) + 1 + VertOffset) << ' '
		    << (Mesh.F(Tri, 2) + 1 + VertOffset) << "\n";
	}

	VertOffset += Mesh.NumVerts();
}

void JOULE::WriteObjDump(const FMesh& Mesh, const char* Path, bool bUseUV)
{
	std::ofstream Obj(Path);
	if (!Obj)
	{
		return;
	}

	Obj << std::setprecision(GObjPrecision);
	int32 VertOffset = 0;
	WriteOne(Obj, Mesh, 0, VertOffset, bUseUV);
}

void JOULE::WriteObjDump(const std::vector<FMesh>& Meshes, const char* Path, bool bUseUV)
{
	std::ofstream Obj(Path);
	if (!Obj)
	{
		return;
	}

	Obj << std::setprecision(GObjPrecision);
	int32 VertOffset = 0;

	for (size_t i = 0; i < Meshes.size(); ++i)
	{
		WriteOne(Obj, Meshes[i], static_cast<int32>(i), VertOffset, bUseUV);
	}
}
