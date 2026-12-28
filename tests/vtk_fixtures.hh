// Written by VTK 9.7 (vtkUnstructuredGridWriter / vtkXMLUnstructuredGridWriter)
// for the same mixed mesh: a voxel and a hexahedron sharing a face, a wedge,
// a pyramid, two tetrahedra and a triangle (ignored). Total volume 8.5.
#pragma once

static const char *vtkLegacy42 = R"VTK(# vtk DataFile Version 4.2
vtk output
ASCII
DATASET UNSTRUCTURED_GRID
POINTS 34 float
0 0 0 1 0 0 0 1 0 
1 1 0 0 0 1 1 0 1 
0 1 1 1 1 1 2 0 0 
2 1 0 2 0 1 2 1 1 
0 0 3 1 0 3 0 1 3 
0 0 5 1 0 5 0 1 5 
3 0 0 5 0 0 5 2 0 
3 2 0 4 1 3 7 0 0 
8 0 0 7 1 0 7 0 1 
9 0 0 11 0 0 9 2 0 
9 0 2 20 0 0 21 0 0 
20 1 0 
METADATA
INFORMATION 1
NAME L2_NORM_RANGE LOCATION vtkDataArray
DATA 2 0 21 

CELLS 7 45
8 0 1 2 3 4 5 6 7 
8 1 8 9 3 5 10 11 7 
6 12 13 14 15 16 17 
5 18 19 20 21 22 
4 23 24 25 26 
4 27 28 29 30 
3 31 32 33 

CELL_TYPES 7
11
12
13
14
10
10
5

)VTK";

static const char *vtkLegacy51 = R"VTK(# vtk DataFile Version 5.1
vtk output
ASCII
DATASET UNSTRUCTURED_GRID
POINTS 34 float
0 0 0 1 0 0 0 1 0 
1 1 0 0 0 1 1 0 1 
0 1 1 1 1 1 2 0 0 
2 1 0 2 0 1 2 1 1 
0 0 3 1 0 3 0 1 3 
0 0 5 1 0 5 0 1 5 
3 0 0 5 0 0 5 2 0 
3 2 0 4 1 3 7 0 0 
8 0 0 7 1 0 7 0 1 
9 0 0 11 0 0 9 2 0 
9 0 2 20 0 0 21 0 0 
20 1 0 
METADATA
INFORMATION 1
NAME L2_NORM_RANGE LOCATION vtkDataArray
DATA 2 0 21 

CELLS 8 38
OFFSETS vtktypeint64
0 8 16 22 27 31 35 38 
CONNECTIVITY vtktypeint64
0 1 2 3 4 5 6 7 1 
8 9 3 5 10 11 7 12 13 
14 15 16 17 18 19 20 21 22 
23 24 25 26 27 28 29 30 31 
32 33 
CELL_TYPES 7
11
12
13
14
10
10
5

)VTK";

static const char *vtuAscii = R"VTK(<?xml version="1.0"?>
<VTKFile type="UnstructuredGrid" version="0.1" byte_order="LittleEndian" header_type="UInt32">
  <UnstructuredGrid>
    <Piece NumberOfPoints="34" NumberOfCells="7">
      <PointData>
      </PointData>
      <CellData>
      </CellData>
      <Points>
        <DataArray type="Float32" Name="Points" NumberOfComponents="3" format="ascii" RangeMin="0" RangeMax="21">
          0 0 0 1 0 0
          0 1 0 1 1 0
          0 0 1 1 0 1
          0 1 1 1 1 1
          2 0 0 2 1 0
          2 0 1 2 1 1
          0 0 3 1 0 3
          0 1 3 0 0 5
          1 0 5 0 1 5
          3 0 0 5 0 0
          5 2 0 3 2 0
          4 1 3 7 0 0
          8 0 0 7 1 0
          7 0 1 9 0 0
          11 0 0 9 2 0
          9 0 2 20 0 0
          21 0 0 20 1 0
          <InformationKey name="L2_NORM_RANGE" location="vtkDataArray" length="2">
            <Value index="0">
              0
            </Value>
            <Value index="1">
              21
            </Value>
          </InformationKey>
        </DataArray>
      </Points>
      <Cells>
        <DataArray type="Int64" Name="connectivity" format="ascii" RangeMin="0" RangeMax="33">
          0 1 2 3 4 5
          6 7 1 8 9 3
          5 10 11 7 12 13
          14 15 16 17 18 19
          20 21 22 23 24 25
          26 27 28 29 30 31
          32 33
        </DataArray>
        <DataArray type="Int64" Name="offsets" format="ascii" RangeMin="8" RangeMax="38">
          8 16 22 27 31 35
          38
        </DataArray>
        <DataArray type="UInt8" Name="types" format="ascii" RangeMin="5" RangeMax="14">
          11 12 13 14 10 10
          5
        </DataArray>
      </Cells>
    </Piece>
  </UnstructuredGrid>
</VTKFile>
)VTK";

static const char *vtuBinary = R"VTK(<?xml version="1.0"?>
<VTKFile type="UnstructuredGrid" version="0.1" byte_order="LittleEndian" header_type="UInt32">
  <UnstructuredGrid>
    <Piece NumberOfPoints="34" NumberOfCells="7">
      <PointData>
      </PointData>
      <CellData>
      </CellData>
      <Points>
        <DataArray type="Float32" Name="Points" NumberOfComponents="3" format="binary" RangeMin="0" RangeMax="21">
          mAEAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAgD8AAIA/AAAAAAAAAAAAAAAAAACAPwAAgD8AAAAAAACAPwAAAAAAAIA/AACAPwAAgD8AAIA/AACAPwAAAEAAAAAAAAAAAAAAAEAAAIA/AAAAAAAAAEAAAAAAAACAPwAAAEAAAIA/AACAPwAAAAAAAAAAAABAQAAAgD8AAAAAAABAQAAAAAAAAIA/AABAQAAAAAAAAAAAAACgQAAAgD8AAAAAAACgQAAAAAAAAIA/AACgQAAAQEAAAAAAAAAAAAAAoEAAAAAAAAAAAAAAoEAAAABAAAAAAAAAQEAAAABAAAAAAAAAgEAAAIA/AABAQAAA4EAAAAAAAAAAAAAAAEEAAAAAAAAAAAAA4EAAAIA/AAAAAAAA4EAAAAAAAACAPwAAEEEAAAAAAAAAAAAAMEEAAAAAAAAAAAAAEEEAAABAAAAAAAAAEEEAAAAAAAAAQAAAoEEAAAAAAAAAAAAAqEEAAAAAAAAAAAAAoEEAAIA/AAAAAA==
          <InformationKey name="L2_NORM_RANGE" location="vtkDataArray" length="2">
            <Value index="0">
              0
            </Value>
            <Value index="1">
              21
            </Value>
          </InformationKey>
        </DataArray>
      </Points>
      <Cells>
        <DataArray type="Int64" Name="connectivity" format="binary" RangeMin="0" RangeMax="33">
          MAEAAAAAAAAAAAAAAQAAAAAAAAACAAAAAAAAAAMAAAAAAAAABAAAAAAAAAAFAAAAAAAAAAYAAAAAAAAABwAAAAAAAAABAAAAAAAAAAgAAAAAAAAACQAAAAAAAAADAAAAAAAAAAUAAAAAAAAACgAAAAAAAAALAAAAAAAAAAcAAAAAAAAADAAAAAAAAAANAAAAAAAAAA4AAAAAAAAADwAAAAAAAAAQAAAAAAAAABEAAAAAAAAAEgAAAAAAAAATAAAAAAAAABQAAAAAAAAAFQAAAAAAAAAWAAAAAAAAABcAAAAAAAAAGAAAAAAAAAAZAAAAAAAAABoAAAAAAAAAGwAAAAAAAAAcAAAAAAAAAB0AAAAAAAAAHgAAAAAAAAAfAAAAAAAAACAAAAAAAAAAIQAAAAAAAAA=
        </DataArray>
        <DataArray type="Int64" Name="offsets" format="binary" RangeMin="8" RangeMax="38">
          OAAAAAgAAAAAAAAAEAAAAAAAAAAWAAAAAAAAABsAAAAAAAAAHwAAAAAAAAAjAAAAAAAAACYAAAAAAAAA
        </DataArray>
        <DataArray type="UInt8" Name="types" format="binary" RangeMin="5" RangeMax="14">
          BwAAAAsMDQ4KCgU=
        </DataArray>
      </Cells>
    </Piece>
  </UnstructuredGrid>
</VTKFile>
)VTK";

static const char *vtuZlibBigEndian = R"VTK(<?xml version="1.0"?>
<VTKFile type="UnstructuredGrid" version="1.0" byte_order="BigEndian" header_type="UInt64" compressor="vtkZLibDataCompressor">
  <UnstructuredGrid>
    <Piece NumberOfPoints="34" NumberOfCells="7">
      <PointData>
      </PointData>
      <CellData>
      </CellData>
      <Points>
        <DataArray type="Float32" Name="Points" NumberOfComponents="3" format="binary" RangeMin="0" RangeMax="21">
          AAAAAAAAAAIAAAAAAAABAAAAAAAAAACYAAAAAAAAAEAAAAAAAAAAPQ==eF5tjdsJADAIA92sGa2jZNTiR+j1IYiaXLBq15h1VO6eP48+NbaQEdjoYe4fEliBTbB1gzEYvxz3WM0sEHEXDXhec2CAAIcGBgZ7IHZwAOIHDHDgiGCCxUFqYGwQAPEdBZDUGyCxgeIOSGywPhB7AZKaFUjsBQjzARngDK0=
          <InformationKey name="L2_NORM_RANGE" location="vtkDataArray" length="2">
            <Value index="0">
              0
            </Value>
            <Value index="1">
              21
            </Value>
          </InformationKey>
        </DataArray>
      </Points>
      <Cells>
        <DataArray type="Int64" Name="connectivity" format="binary" RangeMin="0" RangeMax="33">
          AAAAAAAAAAIAAAAAAAABAAAAAAAAAAAwAAAAAAAAAEEAAAAAAAAAGg==eF5VyyUCwEAAwLAxM8P//zmTE6uJahT9ipkwZcacBUuGr2LN8IevYcvwd+w5cOTEmQtXbtx58OTFmw/fD3e6AYt4XmNgAAMZCMUgC6XloLQ8lFaA0ooADqcAuA==
        </DataArray>
        <DataArray type="Int64" Name="offsets" format="binary" RangeMin="8" RangeMax="38">
          AAAAAAAAAAEAAAAAAAABAAAAAAAAAAA4AAAAAAAAAB0=eF5jYAADDgjFIAClxaC0NJSWh9LKUFoNAA05ALI=
        </DataArray>
        <DataArray type="UInt8" Name="types" format="binary" RangeMin="5" RangeMax="14">
          AAAAAAAAAAEAAAAAAAABAAAAAAAAAAAHAAAAAAAAAA8=eF7j5uHl4+JiBQABTABM
        </DataArray>
      </Cells>
    </Piece>
  </UnstructuredGrid>
</VTKFile>
)VTK";
