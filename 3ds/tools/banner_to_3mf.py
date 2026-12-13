import struct
import zipfile
import zlib
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "TextIR_banner.png"
DESTINATION = ROOT / "TextIR_3D_Model.3mf"
NAMESPACE = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02"
BACKING_COLOR = (5, 9, 15)
PANEL_WIDTH_MM = 128.0
PANEL_THICKNESS_MM = 3.0
BASE_HEIGHT_TENTHS = 22
RELIEF_HEIGHT_TENTHS = 8
CORNER_SEPARATION_MM = 0.05


def paeth_predictor(left, above, upper_left):
    estimate = left + above - upper_left
    distances = (
        abs(estimate - left),
        abs(estimate - above),
        abs(estimate - upper_left),
    )
    return (left, above, upper_left)[distances.index(min(distances))]


def read_png(path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG file")

    offset = 8
    compressed = bytearray()
    width = height = bit_depth = color_type = interlace = None
    while offset < len(data):
        length = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4:offset + 8]
        chunk = data[offset + 8:offset + 8 + length]
        offset += length + 12

        if chunk_type == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(
                ">IIBBBBB", chunk
            )
        elif chunk_type == b"IDAT":
            compressed.extend(chunk)
        elif chunk_type == b"IEND":
            break

    if bit_depth != 8 or color_type not in (2, 6) or interlace != 0:
        raise ValueError("Banner PNG must be non-interlaced 8-bit RGB or RGBA")

    channels = 3 if color_type == 2 else 4
    stride = width * channels
    scanlines = zlib.decompress(compressed)
    rows = []
    previous = bytearray(stride)
    cursor = 0

    for _ in range(height):
        filter_type = scanlines[cursor]
        cursor += 1
        row = bytearray(scanlines[cursor:cursor + stride])
        cursor += stride

        for index in range(stride):
            left = row[index - channels] if index >= channels else 0
            above = previous[index]
            upper_left = previous[index - channels] if index >= channels else 0

            if filter_type == 1:
                predictor = left
            elif filter_type == 2:
                predictor = above
            elif filter_type == 3:
                predictor = (left + above) // 2
            elif filter_type == 4:
                predictor = paeth_predictor(left, above, upper_left)
            elif filter_type == 0:
                predictor = 0
            else:
                raise ValueError(f"Unsupported PNG filter type: {filter_type}")

            row[index] = (row[index] + predictor) & 0xFF

        rows.append(row)
        previous = row

    pixels = []
    for row in rows:
        colors = []
        for x in range(width):
            start = x * channels
            red, green, blue = row[start:start + 3]
            if channels == 4:
                alpha = row[start + 3]
                red = (red * alpha + BACKING_COLOR[0] * (255 - alpha) + 127) // 255
                green = (green * alpha + BACKING_COLOR[1] * (255 - alpha) + 127) // 255
                blue = (blue * alpha + BACKING_COLOR[2] * (255 - alpha) + 127) // 255
            colors.append((red, green, blue))
        pixels.append(colors)

    return width, height, pixels


def color_hex(color):
    return "#{:02X}{:02X}{:02X}FF".format(*color)


def is_raised(color):
    red, green, blue = color
    return min(color) >= 100 or (
        green >= 85
        and blue >= 110
        and green - red >= 35
        and blue - red >= 55
    )


def make_model(width, height, pixels):
    scale = PANEL_WIDTH_MM / width
    palette = sorted({color for row in pixels for color in row} | {BACKING_COLOR})
    palette_index = {color: index for index, color in enumerate(palette)}
    backing_index = palette_index[BACKING_COLOR]
    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        f'<model xmlns="{NAMESPACE}" unit="millimeter" xml:lang="en-US">',
        "<metadata name=\"Title\">TextIR 3D banner relief</metadata>",
        "<metadata name=\"Application\">TextIR banner_to_3mf.py</metadata>",
        f'<metadata name="RasterWidth">{width}</metadata>',
        f'<metadata name="RasterHeight">{height}</metadata>',
        "<resources>",
        '<basematerials id="1">',
    ]

    for index, color in enumerate(palette):
        name = "Backing" if color == BACKING_COLOR else f"Banner color {index:03d}"
        lines.append(
            f'<base name="{name}" displaycolor="{color_hex(color)}" />'
        )

    lines.extend((
        "</basematerials>",
        '<object id="2" type="model" name="TextIR raised banner relief">',
        "<mesh>",
    ))

    vertices = []
    vertex_ids = {}
    triangles = []

    def vertex_id(x, y, z_tenths):
        key = (x, y, z_tenths)
        if key not in vertex_ids:
            vertex_ids[key] = len(vertices)
            vertices.append(
                f'<vertex x="{x * scale:.3f}" y="{y * scale:.3f}" '
                f'z="{z_tenths / 10:.3f}" />'
            )
        return vertex_ids[key]

    def pixel_vertex(cell_x, cell_y, x, y, z_tenths):
        # Chamfer diagonal-only raised contacts so the relief remains manifold.
        is_raised_top = z_tenths == BASE_HEIGHT_TENTHS + RELIEF_HEIGHT_TENTHS
        if is_raised_top and (x, y) in ambiguous_vertices:
            separation = CORNER_SEPARATION_MM / scale
            x += separation if cell_x >= x else -separation
            y += separation if cell_y >= y else -separation
        return vertex_id(x, y, z_tenths)

    def add_triangle(first, second, third, material):
        triangles.append(
            f'<triangle v1="{first}" v2="{second}" v3="{third}" '
            f'pid="1" p1="{material}" />'
        )

    def add_wall(corners, material, reverse=False):
        bottom_left, bottom_right, top_left, top_right = corners
        if reverse:
            add_triangle(bottom_left, top_left, bottom_right, material)
            add_triangle(bottom_right, top_left, top_right, material)
        else:
            add_triangle(bottom_left, bottom_right, top_left, material)
            add_triangle(bottom_right, top_right, top_left, material)

    raised_pixels = [
        [is_raised(color) for color in row]
        for row in pixels
    ]
    geometry_raised = [
        [raised_pixels[height - 1 - y][x] for x in range(width)]
        for y in range(height)
    ]
    ambiguous_vertices = set()
    for y in range(1, height):
        for x in range(1, width):
            south_west = geometry_raised[y - 1][x - 1]
            south_east = geometry_raised[y - 1][x]
            north_west = geometry_raised[y][x - 1]
            north_east = geometry_raised[y][x]
            if (south_west and north_east and not south_east and not north_west) or (
                south_east and north_west and not south_west and not north_east
            ):
                ambiguous_vertices.add((x, y))

    for y in range(height):
        image_y = height - 1 - y
        for x in range(width):
            color = pixels[image_y][x]
            material = palette_index[color]
            top_z = BASE_HEIGHT_TENTHS + (
                RELIEF_HEIGHT_TENTHS if raised_pixels[image_y][x] else 0
            )

            bottom_left = vertex_id(x, y, 0)
            bottom_right = vertex_id(x + 1, y, 0)
            bottom_top_left = vertex_id(x, y + 1, 0)
            bottom_top_right = vertex_id(x + 1, y + 1, 0)
            add_triangle(bottom_left, bottom_top_left, bottom_right, backing_index)
            add_triangle(bottom_right, bottom_top_left, bottom_top_right, backing_index)

            top_left = pixel_vertex(x, y, x, y, top_z)
            top_right = pixel_vertex(x, y, x + 1, y, top_z)
            top_upper_left = pixel_vertex(x, y, x, y + 1, top_z)
            top_upper_right = pixel_vertex(x, y, x + 1, y + 1, top_z)
            add_triangle(top_left, top_right, top_upper_left, material)
            add_triangle(top_right, top_upper_right, top_upper_left, material)

            if not raised_pixels[image_y][x]:
                continue

            high_z = BASE_HEIGHT_TENTHS + RELIEF_HEIGHT_TENTHS
            if x == 0 or not raised_pixels[image_y][x - 1]:
                add_wall((
                    vertex_id(x, y, BASE_HEIGHT_TENTHS),
                    vertex_id(x, y + 1, BASE_HEIGHT_TENTHS),
                    pixel_vertex(x, y, x, y, high_z),
                    pixel_vertex(x, y, x, y + 1, high_z),
                ), material, reverse=True)
            if x == width - 1 or not raised_pixels[image_y][x + 1]:
                add_wall((
                    vertex_id(x + 1, y, BASE_HEIGHT_TENTHS),
                    vertex_id(x + 1, y + 1, BASE_HEIGHT_TENTHS),
                    pixel_vertex(x, y, x + 1, y, high_z),
                    pixel_vertex(x, y, x + 1, y + 1, high_z),
                ), material)
            if y == 0 or not raised_pixels[image_y + 1][x]:
                add_wall((
                    vertex_id(x, y, BASE_HEIGHT_TENTHS),
                    vertex_id(x + 1, y, BASE_HEIGHT_TENTHS),
                    pixel_vertex(x, y, x, y, high_z),
                    pixel_vertex(x, y, x + 1, y, high_z),
                ), material)
            if y == height - 1 or not raised_pixels[image_y - 1][x]:
                add_wall((
                    vertex_id(x, y + 1, BASE_HEIGHT_TENTHS),
                    vertex_id(x + 1, y + 1, BASE_HEIGHT_TENTHS),
                    pixel_vertex(x, y, x, y + 1, high_z),
                    pixel_vertex(x, y, x + 1, y + 1, high_z),
                ), material, reverse=True)

    # Close the panel's outer walls; raised edge pixels add their own relief walls.
    for x in range(width):
        add_wall((
            vertex_id(x, 0, 0),
            vertex_id(x + 1, 0, 0),
            vertex_id(x, 0, BASE_HEIGHT_TENTHS),
            vertex_id(x + 1, 0, BASE_HEIGHT_TENTHS),
        ), backing_index)
        add_wall((
            vertex_id(x, height, 0),
            vertex_id(x + 1, height, 0),
            vertex_id(x, height, BASE_HEIGHT_TENTHS),
            vertex_id(x + 1, height, BASE_HEIGHT_TENTHS),
        ), backing_index, reverse=True)
    for y in range(height):
        add_wall((
            vertex_id(0, y, 0),
            vertex_id(0, y + 1, 0),
            vertex_id(0, y, BASE_HEIGHT_TENTHS),
            vertex_id(0, y + 1, BASE_HEIGHT_TENTHS),
        ), backing_index, reverse=True)
        add_wall((
            vertex_id(width, y, 0),
            vertex_id(width, y + 1, 0),
            vertex_id(width, y, BASE_HEIGHT_TENTHS),
            vertex_id(width, y + 1, BASE_HEIGHT_TENTHS),
        ), backing_index)

    lines.extend(("<vertices>", *vertices, "</vertices><triangles>", *triangles))

    lines.extend((
        "</triangles></mesh></object>",
        "</resources>",
        '<build><item objectid="2" /></build>',
        "</model>",
    ))
    return "\n".join(lines), len(palette), sum(map(sum, raised_pixels))


def main():
    width, height, pixels = read_png(SOURCE)
    model, color_count, raised_pixel_count = make_model(width, height, pixels)
    content_types = (
        '<?xml version="1.0" encoding="UTF-8"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" '
        'ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="model" '
        'ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/>'
        "</Types>"
    )
    relationships = (
        '<?xml version="1.0" encoding="UTF-8"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Target="/3D/3dmodel.model" Id="rel0" '
        'Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>'
        "</Relationships>"
    )

    with zipfile.ZipFile(DESTINATION, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        archive.writestr("[Content_Types].xml", content_types)
        archive.writestr("_rels/.rels", relationships)
        archive.writestr("3D/3dmodel.model", model)

    print(
        f"Created {DESTINATION.name}: {width} x {height} pixels, "
        f"{PANEL_WIDTH_MM:.1f} x {height * PANEL_WIDTH_MM / width:.1f} x "
        f"{PANEL_THICKNESS_MM:.1f} mm, {raised_pixel_count} raised pixels, "
        f"{color_count} colors"
    )


if __name__ == "__main__":
    main()
