import argparse
import base64
import json
import math
import struct
import subprocess
import sys
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path


NAMESPACE = {"m": "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"}
MODEL_NS = NAMESPACE["m"]
CGFX_LIMIT = 0x80000
MODEL_WIDTH = 26.0
BASE_DEPTH = 0.8
RELIEF_DEPTH = 0.5
RELIEF_LIFT = 0.01
MATERIALS = (
    ("TextIR backing", (0.025, 0.055, 0.095, 1.0)),
    ("TextIR cyan", (0.035, 0.75, 0.98, 1.0)),
    ("TextIR white", (0.94, 0.97, 1.0, 1.0)),
)


def load_relief(archive_path):
    with zipfile.ZipFile(archive_path) as archive:
        model = ET.fromstring(archive.read("3D/3dmodel.model"))

    vertices_element = model.find(".//m:vertices", NAMESPACE)
    triangles_element = model.find(".//m:triangles", NAMESPACE)
    if vertices_element is None or triangles_element is None:
        raise ValueError(f"{archive_path} has no 3MF mesh")

    vertices = [
        (
            float(vertex.attrib["x"]),
            float(vertex.attrib["y"]),
            float(vertex.attrib["z"]),
        )
        for vertex in vertices_element
    ]
    xs = sorted({point[0] for point in vertices})
    ys = sorted({point[1] for point in vertices})
    zs = sorted({point[2] for point in vertices})
    if len(xs) < 2 or len(ys) < 2 or len(zs) < 3:
        raise ValueError("The 3MF needs a panel and a raised surface")

    raster_width = model.find("m:metadata[@name='RasterWidth']", NAMESPACE)
    raster_height = model.find("m:metadata[@name='RasterHeight']", NAMESPACE)
    if raster_width is None or raster_height is None:
        raise ValueError("The 3MF is missing its banner raster dimensions")
    width = int(raster_width.text)
    height = int(raster_height.text)
    x_step = (xs[-1] - xs[0]) / width
    y_step = (ys[-1] - ys[0]) / height
    colors_element = model.find(".//m:basematerials", NAMESPACE)
    if colors_element is None:
        raise ValueError("The 3MF has no base-material palette")
    colors = [
        tuple(int(base.attrib["displaycolor"][i:i + 2], 16) for i in (1, 3, 5))
        for base in colors_element
    ]

    raised_cells = {}
    raised_z = zs[-1]
    for triangle in triangles_element:
        points = [vertices[int(triangle.attrib[f"v{i}"])] for i in (1, 2, 3)]
        if not all(math.isclose(point[2], raised_z, abs_tol=0.0001) for point in points):
            continue

        center_x = sum(point[0] for point in points) / 3
        center_y = sum(point[1] for point in points) / 3
        cell_x = int((center_x - xs[0]) / x_step)
        cell_y = int((center_y - ys[0]) / y_step)
        material_index = int(triangle.attrib["p1"])
        red, green, blue = colors[material_index]
        category = 1 if green > red * 1.25 and blue > red * 1.4 else 2
        raised_cells[cell_x, cell_y] = category

    if not raised_cells:
        raise ValueError("The 3MF contains no raised banner artwork")

    active_rectangles = {}
    rectangles = []
    for y in range(height):
        runs = []
        x = 0
        while x < width:
            category = raised_cells.get((x, y))
            if category is None:
                x += 1
                continue
            start = x
            x += 1
            while x < width and raised_cells.get((x, y)) == category:
                x += 1
            runs.append((start, x, category))

        current_runs = set(runs)
        for run, start_y in list(active_rectangles.items()):
            if run not in current_runs:
                rectangles.append((*run[:2], start_y, y, run[2]))
                del active_rectangles[run]
        for run in runs:
            active_rectangles.setdefault(run, y)

    for run, start_y in active_rectangles.items():
        rectangles.append((*run[:2], start_y, height, run[2]))

    return (
        xs[0], ys[0], xs[-1], ys[-1], zs[-2], raised_z,
        width, height, x_step, y_step, rectangles,
    )


def make_box_writer():
    streams = {0: (bytearray(), bytearray()), 1: (bytearray(), bytearray()), 2: (bytearray(), bytearray())}

    def add_box(material, bounds):
        x0, y0, z0, x1, y1, z1 = bounds
        faces = (
            (((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)), (0, 0, 1)),
            (((x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0)), (0, 0, -1)),
            (((x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (x1, y1, z0)), (0, 1, 0)),
            (((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)), (0, -1, 0)),
            (((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)), (1, 0, 0)),
            (((x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)), (-1, 0, 0)),
        )
        positions, indices = streams[material]
        for corners, normal in faces:
            first = len(positions) // 24
            for corner in corners:
                positions.extend(struct.pack("<6f", *corner, *normal))
            indices.extend(struct.pack("<6H", first, first + 1, first + 2, first, first + 2, first + 3))

    return add_box, streams


def write_gltf(output_path, model_data):
    (
        x_min, y_min, x_max, y_max, base_z, raised_z,
        width, height, x_step, y_step, rectangles,
    ) = model_data
    scale = MODEL_WIDTH / (x_max - x_min)
    model_height = (y_max - y_min) * scale
    x_offset = -MODEL_WIDTH / 2
    y_offset = -model_height / 2
    relief_scale = RELIEF_DEPTH / (raised_z - base_z)

    add_box, streams = make_box_writer()
    add_box(0, (
        x_offset,
        y_offset,
        -BASE_DEPTH,
        -x_offset,
        -y_offset,
        0,
    ))

    if width == 0 or height == 0:
        raise ValueError("The 3MF raised artwork has no area")
    for x0, x1, y0, y1, material in rectangles:
        add_box(material, (
            x_offset + x0 * x_step * scale,
            y_offset + y0 * y_step * scale,
            RELIEF_LIFT,
            x_offset + x1 * x_step * scale,
            y_offset + y1 * y_step * scale,
            (raised_z - base_z) * relief_scale + RELIEF_LIFT,
        ))

    binary = bytearray()
    buffer_views = []
    accessors = []
    primitives = []

    def add_view(data, target, byte_stride=None):
        while len(binary) % 4:
            binary.append(0)
        offset = len(binary)
        binary.extend(data)
        view_index = len(buffer_views)
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data), "target": target}
        if byte_stride is not None:
            view["byteStride"] = byte_stride
        buffer_views.append(view)
        return view_index

    for material_index, (positions, indices) in streams.items():
        if not indices:
            continue
        vertex_count = len(positions) // 24
        position_values = [
            struct.unpack_from("<3f", positions, offset)
            for offset in range(0, len(positions), 24)
        ]
        position_view = add_view(positions, 34962, 24)
        index_view = add_view(indices, 34963)
        position_accessor = len(accessors)
        accessors.append({
            "bufferView": position_view,
            "componentType": 5126,
            "count": vertex_count,
            "type": "VEC3",
            "min": [min(p[axis] for p in position_values) for axis in range(3)],
            "max": [max(p[axis] for p in position_values) for axis in range(3)],
        })
        normal_accessor = len(accessors)
        accessors.append({
            "bufferView": position_view,
            "byteOffset": 12,
            "componentType": 5126,
            "count": vertex_count,
            "type": "VEC3",
        })
        index_accessor = len(accessors)
        accessors.append({
            "bufferView": index_view,
            "componentType": 5123,
            "count": len(indices) // 2,
            "type": "SCALAR",
        })
        primitives.append({
            "attributes": {"POSITION": position_accessor, "NORMAL": normal_accessor},
            "indices": index_accessor,
            "material": material_index,
        })

    gltf = {
        "asset": {"version": "2.0", "generator": "TextIR 3MF banner converter"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "TextIR raised banner", "mesh": 0}],
        "meshes": [{"name": "TextIR raised banner", "primitives": primitives}],
        "materials": [{
            "name": name,
            "pbrMetallicRoughness": {
                "baseColorFactor": color,
                "metallicFactor": 0,
                "roughnessFactor": 1,
            },
        } for name, color in MATERIALS],
        "buffers": [{
            "byteLength": len(binary),
            "uri": "data:application/octet-stream;base64," + base64.b64encode(binary).decode("ascii"),
        }],
        "bufferViews": buffer_views,
        "accessors": accessors,
    }
    output_path.write_text(json.dumps(gltf, separators=(",", ":")), encoding="utf-8")


def convert_to_cgfx(pycgfx_root, gltf_path, cgfx_path):
    sys.path.insert(0, str(pycgfx_root))
    try:
        import gltflib
        import main as pycgfx
        from cgfx.mtob import ColorFloat, FragmentLightingFlags
        from cgfx.primitives import VertexAttributeUsage
    except ImportError as error:
        raise RuntimeError(
            "3D banner dependencies are missing; install tools/requirements-3d-banner.txt"
        ) from error

    gltf = gltflib.GLTF.load(str(gltf_path), load_file_resources=True)
    cgfx = pycgfx.convert_gltf(gltf)
    if list(cgfx.data.models) != ["COMMON"]:
        raise ValueError(f"Expected a COMMON 3D banner model, got {list(cgfx.data.models)}")
    model = cgfx.data.models["COMMON"]
    skeleton = model.skeleton
    for mesh in model.meshes.data.contents:
        matching_bone = next(
            (name for name in skeleton.bones if mesh.name == name or mesh.name.startswith(name + "_")),
            None,
        )
        if matching_bone is None:
            raise ValueError(f"Could not assign banner mesh {mesh.name!r} to its 3D node")
        mesh.mesh_node_name = matching_bone

    for shape in model.shapes.data.contents:
        for primitive_set in shape.primitive_sets.data.contents:
            if primitive_set.skinning_mode != 0:
                raise ValueError("The banner model unexpectedly uses skinning")
        for attribute in shape.vertex_attributes.data.contents:
            streams = getattr(attribute, "vertex_streams", None)
            for stream in streams.data.contents if streams is not None else (attribute,):
                if stream.usage in (VertexAttributeUsage.BoneIndex, VertexAttributeUsage.BoneWeight):
                    raise ValueError("The banner model contains skinning attributes")

    for material_name in model.materials:
        material = model.materials[material_name]
        material.material_color.constant[0] = ColorFloat(0, 0, 0, 1)
        stage = material.fragment_shader.texture_combiners[2]
        stage.src_rgb = 0xFFF
        stage.combine_rgb = 0
        material.fragment_shader.fragment_lighting.flags = FragmentLightingFlags(0)
        material.fragment_shader.fragment_lighting_table.distribution_0_sampler = None

    data = pycgfx.write(cgfx)
    if data[:4] != b"CGFX":
        raise ValueError("The converter did not produce a CGFX banner model")
    if len(data) >= CGFX_LIMIT:
        raise ValueError(f"3D banner CGFX exceeds the HOME Menu limit: {len(data)} bytes")
    cgfx_path.write_bytes(data)
    print(f"Built 3D banner CGFX: {len(data)} bytes")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input_3mf", type=Path)
    parser.add_argument("output_gltf", type=Path)
    parser.add_argument("output_cgfx", type=Path)
    parser.add_argument("--pycgfx-root", type=Path, required=True)
    args = parser.parse_args()

    model_data = load_relief(args.input_3mf)
    write_gltf(args.output_gltf, model_data)
    rectangles = model_data[-1]
    print(f"Converted 3MF relief into a 3D scene ({len(rectangles)} merged raised regions)")
    convert_to_cgfx(args.pycgfx_root, args.output_gltf, args.output_cgfx)


if __name__ == "__main__":
    main()
