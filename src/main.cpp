#define NOMINMAX
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using winrt::Windows::Data::Json::JsonObject;

struct Vec3 {
    double x, y, z;
};

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 unit(Vec3 v) {
    const double length = std::hypot(v.x, v.y, v.z);
    if (length == 0) return {};
    return {v.x / length, v.y / length, v.z / length};
}

enum class Model { lambert, blinnPhong, orenNayar };
enum class Format { obj, ply, vrml };

struct Config {
    fs::path depthMap, geometry, bitmap;
    Format format;
    Model model;
    int width, height;
    double zScale, intensity, ambient, diffuse, specular, shininess, roughness;
    Vec3 light, baseColor, eye, target;
};

double number(const JsonObject& object, const wchar_t* key, double lo, double hi) {
    const double value = object.GetNamedNumber(key);
    if (!std::isfinite(value) || value < lo || value > hi)
        throw std::runtime_error("Number out of range: " + winrt::to_string(key));
    return value;
}

int integer(double value, const char* message) {
    if (value != std::floor(value)) throw std::runtime_error(message);
    return static_cast<int>(value);
}

Vec3 vector(const JsonObject& object, const wchar_t* key, double lo, double hi) {
    const auto array = object.GetNamedArray(key);
    if (array.Size() != 3) throw std::runtime_error("Expected a 3-component vector");
    const Vec3 v{array.GetNumberAt(0), array.GetNumberAt(1), array.GetNumberAt(2)};
    for (double s : {v.x, v.y, v.z})
        if (!std::isfinite(s) || s < lo || s > hi)
            throw std::runtime_error("Vector out of range: " + winrt::to_string(key));
    return v;
}

Config readConfig(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open JSON configuration");
    std::string contents{std::istreambuf_iterator<char>(file), {}};
    if (contents.compare(0, 3, "\xEF\xBB\xBF") == 0) contents.erase(0, 3);
    const auto json = JsonObject::Parse(winrt::to_hstring(contents));
    const auto input = json.GetNamedObject(L"input");
    const auto output = json.GetNamedObject(L"output");
    const auto model = json.GetNamedObject(L"reflection_model");
    const auto light = json.GetNamedObject(L"light");
    const auto camera = json.GetNamedObject(L"camera");
    const auto name = model.GetNamedString(L"name");
    const auto format = output.GetNamedString(L"format");
    Config cfg{};
    if (name == L"lambert") cfg.model = Model::lambert;
    else if (name == L"blinn-phong") cfg.model = Model::blinnPhong;
    else if (name == L"oren-nayar") cfg.model = Model::orenNayar;
    else throw std::runtime_error("Unknown reflection model");
    if (format == L"obj") cfg.format = Format::obj;
    else if (format == L"ply") cfg.format = Format::ply;
    else if (format == L"vrml") cfg.format = Format::vrml;
    else throw std::runtime_error("Expected output.format: obj, ply or vrml");

    cfg.depthMap = path.parent_path() / input.GetNamedString(L"file_name").c_str();
    cfg.geometry = path.parent_path() / output.GetNamedString(L"file_name").c_str();
    cfg.bitmap = path.parent_path() / output.GetNamedString(L"image_name").c_str();
    const auto extension = cfg.format == Format::vrml ? L".wrl" : cfg.format == Format::obj
        ? L".obj" : L".ply";
    if (cfg.geometry.extension() != extension || cfg.bitmap.extension() != L".bmp")
        throw std::runtime_error("Output extensions must match their formats");
    if (cfg.depthMap.extension() != L".dat")
        throw std::runtime_error("Expected a .dat input file");
    cfg.width = integer(number(output, L"width", 32, 4096), "Invalid image width");
    cfg.height = integer(number(output, L"height", 32, 4096), "Invalid image height");
    cfg.zScale = number(input, L"z_scale", 0.0001, 10000);
    cfg.intensity = number(light, L"intensity", 0, 10);
    cfg.ambient = number(light, L"ambient", 0, 1);
    cfg.light = unit(vector(light, L"direction", -1e6, 1e6));
    cfg.eye = vector(camera, L"eye", -1e12, 1e12);
    cfg.target = vector(camera, L"target", -1e12, 1e12);
    if (dot(cfg.light, cfg.light) == 0 || dot(cfg.eye - cfg.target, cfg.eye - cfg.target) == 0)
        throw std::runtime_error("Light and camera directions must be nonzero");
    cfg.baseColor = vector(model, L"color", 0, 1);
    cfg.diffuse = number(model, L"diffuse", 0, 1);
    if (cfg.model == Model::blinnPhong) {
        cfg.specular = number(model, L"specular", 0, 1);
        cfg.shininess = number(model, L"shininess", 1, 512);
    }
    if (cfg.model == Model::orenNayar)
        cfg.roughness = number(model, L"roughness_deg", 0, 90);
    return cfg;
}

struct DepthMap {
    int width, height;
    std::vector<double> samples;
};

DepthMap readDepthMap(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    constexpr int maxSamples = 8'000'000;
    if (!file) throw std::runtime_error("Cannot open depth map");
    const auto bytes = static_cast<std::streamoff>(file.tellg());
    file.seekg(0);
    std::array<double, 2> size{};
    if (!file.read(reinterpret_cast<char*>(size.data()), sizeof(size)))
        throw std::runtime_error("Incomplete depth map header");
    for (double dimension : size)
        if (!std::isfinite(dimension) || dimension < 2 || dimension > maxSamples)
            throw std::runtime_error("Invalid depth map dimensions");
    const int height = integer(size[0], "Fractional map height");
    const int width = integer(size[1], "Fractional map width");
    const auto count = static_cast<std::int64_t>(width) * height;
    if (count > maxSamples || bytes != 16 + 8 * count)
        throw std::runtime_error("Depth map size does not match the header");
    DepthMap map{width, height, std::vector<double>(static_cast<size_t>(count))};
    if (!file.read(reinterpret_cast<char*>(map.samples.data()), 8 * count))
        throw std::runtime_error("Cannot read depth samples");
    for (double d : map.samples)
        if (!std::isfinite(d) || std::abs(d) > 1e12)
            throw std::runtime_error("Invalid depth sample");
    return map;
}

using Triangle = std::array<int, 3>;
struct Mesh {
    std::vector<Vec3> points, normals;
    std::vector<Triangle> triangles;
};

void addTriangle(Mesh& mesh, int a, int b, int c) {
    if (a < 0 || b < 0 || c < 0) return;
    mesh.triangles.push_back({a, b, c});
    const Vec3 normal = cross(mesh.points[b] - mesh.points[a], mesh.points[c] - mesh.points[a]);
    for (int i : {a, b, c}) mesh.normals[i] = mesh.normals[i] + normal;
}

Mesh triangulate(const DepthMap& map, double scale) {
    Mesh mesh;
    double minDepth = std::numeric_limits<double>::infinity();
    for (double d : map.samples)
        if (d != 0) minDepth = std::min(minDepth, d);
    std::vector<int> index(map.samples.size(), -1);
    for (int row = 0; row < map.height; ++row) {
        for (int col = 0; col < map.width; ++col) {
            const int i = row * map.width + col;
            const double d = map.samples[i];
            if (d == 0) continue;
            index[i] = static_cast<int>(mesh.points.size());
            mesh.points.push_back({double(col), double(map.height - 1 - row), (d - minDepth) * scale});
        }
    }
    mesh.normals.resize(mesh.points.size());
    for (int row = 0; row + 1 < map.height; ++row) {
        for (int col = 0; col + 1 < map.width; ++col) {
            const int i = row * map.width + col;
            const int a = index[i], b = index[i + 1];
            const int c = index[i + map.width], d = index[i + map.width + 1];
            // The alternative diagonal preserves cells with b or c missing.
            if (b >= 0 && c >= 0) {
                addTriangle(mesh, a, c, b);
                addTriangle(mesh, b, c, d);
            } else {
                addTriangle(mesh, a, c, d);
                addTriangle(mesh, a, d, b);
            }
        }
    }
    if (mesh.triangles.empty()) throw std::runtime_error("Depth map contains no surface");
    for (Vec3& normal : mesh.normals) normal = unit(normal);
    return mesh;
}

void writeMesh(const Mesh& mesh, const Config& cfg) {
    fs::create_directories(cfg.geometry.parent_path());
    std::ofstream out(cfg.geometry);
    if (!out) throw std::runtime_error("Cannot open geometry output");
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    if (cfg.format == Format::obj) {
        out << "# Depth map surface\no DepthSurface\n";
        for (const Vec3 p : mesh.points) out << "v " << p.x << ' ' << p.y << ' ' << p.z << '\n';
        for (const Vec3 n : mesh.normals) out << "vn " << n.x << ' ' << n.y << ' ' << n.z << '\n';
        for (const auto& face : mesh.triangles) {
            out << 'f';
            for (int i : face) out << ' ' << i + 1 << "//" << i + 1;
            out << '\n';
        }
    } else if (cfg.format == Format::ply) {
        out << "ply\nformat ascii 1.0\nelement vertex " << mesh.points.size()
            << "\nproperty double x\nproperty double y\nproperty double z\nelement face "
            << mesh.triangles.size() << "\nproperty list uchar int vertex_indices\nend_header\n";
        for (const Vec3 p : mesh.points) out << p.x << ' ' << p.y << ' ' << p.z << '\n';
        for (const auto& f : mesh.triangles) out << "3 " << f[0] << ' ' << f[1] << ' ' << f[2] << '\n';
    } else {
        out << "#VRML V2.0 utf8\nShape { geometry IndexedFaceSet {\n"
            << "solid FALSE\ncreaseAngle 3.14159\ncoord Coordinate { point [\n";
        for (const Vec3 p : mesh.points) out << p.x << ' ' << p.y << ' ' << p.z << ",\n";
        out << "] }\ncoordIndex [\n";
        for (const auto& f : mesh.triangles) out << f[0] << ' ' << f[1] << ' ' << f[2] << " -1,\n";
        out << "]\n} }\n";
    }
    out.close();
    if (!out) throw std::runtime_error("Cannot write geometry output");
}

double orenNayar(Vec3 n, Vec3 l, Vec3 v, double nl, double nv, double roughness) {
    const double sigma = roughness * 0.017453292519943295;
    const double s2 = sigma * sigma;
    const double a = 1 - s2 / (2 * (s2 + 0.33));
    const double b = 0.45 * s2 / (s2 + 0.09);
    // Product of the tangential lengths equals sin(alpha) * sin(beta).
    const double azimuthTerm = std::max(0.0, dot(l - n * nl, v - n * nv));
    return a + b * azimuthTerm / std::max({nl, nv, 1e-8});
}

using Pixel = std::array<std::uint8_t, 3>;

std::uint8_t encodeChannel(double linear) {
    linear = std::clamp(linear, 0.0, 1.0);
    const double srgb = linear <= 0.0031308
        ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
    return static_cast<std::uint8_t>(std::lround(srgb * 255));
}

Pixel shade(Vec3 n, Vec3 view, Vec3 half, const Config& cfg) {
    const double nl = std::clamp(dot(n, cfg.light), 0.0, 1.0);
    const double nv = std::clamp(dot(n, view), 0.0, 1.0);
    double diffuse = 0, specular = 0;
    if (nl > 0 && nv > 0) {
        diffuse = cfg.diffuse * nl;
        if (cfg.model == Model::blinnPhong)
            specular = cfg.specular * std::pow(std::clamp(dot(n, half), 0.0, 1.0), cfg.shininess);
        if (cfg.model == Model::orenNayar)
            diffuse *= orenNayar(n, cfg.light, view, nl, nv, cfg.roughness);
    }
    const Vec3 color = cfg.baseColor * (cfg.ambient + cfg.intensity * diffuse);
    const double highlight = cfg.intensity * specular;
    return {encodeChannel(color.x + highlight), encodeChannel(color.y + highlight),
            encodeChannel(color.z + highlight)};
}

double edge(Vec3 a, Vec3 b, double x, double y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

std::vector<Pixel> render(const Mesh& mesh, const Config& cfg) {
    const Vec3 view = unit(cfg.eye - cfg.target);
    const Vec3 worldUp = std::abs(view.y) > 0.999 ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const Vec3 right = unit(cross(worldUp, view));
    const Vec3 up = cross(view, right);
    const Vec3 half = unit(cfg.light + view);
    std::vector<Vec3> projected;
    projected.reserve(mesh.points.size());
    double minX = INFINITY, minY = INFINITY, maxX = -INFINITY, maxY = -INFINITY;
    for (const Vec3 p : mesh.points) {
        const Vec3 q = p - cfg.target;
        const Vec3 s{dot(q, right), dot(q, up), dot(q, view)};
        projected.push_back(s);
        minX = std::min(minX, s.x);
        maxX = std::max(maxX, s.x);
        minY = std::min(minY, s.y);
        maxY = std::max(maxY, s.y);
    }
    const double fit = 0.9 / std::max((maxX - minX) / cfg.width, (maxY - minY) / cfg.height);
    for (Vec3& p : projected) {
        p.x = (p.x - (minX + maxX) / 2) * fit + cfg.width / 2.0;
        p.y = ((minY + maxY) / 2 - p.y) * fit + cfg.height / 2.0;
    }
    const size_t count = static_cast<size_t>(cfg.width) * cfg.height;
    std::vector<Pixel> image(count, Pixel{239, 243, 246});
    std::vector<double> depth(count, -INFINITY);
    for (const auto& f : mesh.triangles) {
        const Vec3 a = projected[f[0]], b = projected[f[1]], c = projected[f[2]];
        const double area = edge(a, b, c.x, c.y);
        if (std::abs(area) < 1e-10) continue;
        const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
        const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
        const int x1 = std::min(cfg.width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
        const int y1 = std::min(cfg.height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const double u = edge(b, c, x + 0.5, y + 0.5) / area;
                const double v = edge(c, a, x + 0.5, y + 0.5) / area;
                const double w = edge(a, b, x + 0.5, y + 0.5) / area;
                if (std::min({u, v, w}) < -1e-9) continue;
                const double z = u * a.z + v * b.z + w * c.z;
                const auto i = static_cast<size_t>(y) * cfg.width + x;
                if (z <= depth[i]) continue;
                depth[i] = z;
                const Vec3 n = mesh.normals[f[0]] * u + mesh.normals[f[1]] * v + mesh.normals[f[2]] * w;
                image[i] = shade(unit(n), view, half, cfg);
            }
        }
    }
    return image;
}

void writeLE(std::ostream& out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out.put(static_cast<char>((value >> (8 * i)) & 255));
}

void writeBmp(const std::vector<Pixel>& image, const Config& cfg) {
    fs::create_directories(cfg.bitmap.parent_path());
    std::ofstream out(cfg.bitmap, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot open BMP output");
    const int stride = (cfg.width * 3 + 3) & ~3;
    const int size = stride * cfg.height;
    out << "BM";
    writeLE(out, 54 + size, 4);
    writeLE(out, 0, 4);
    writeLE(out, 54, 4);
    writeLE(out, 40, 4);
    writeLE(out, cfg.width, 4);
    writeLE(out, cfg.height, 4);
    writeLE(out, 1, 2);
    writeLE(out, 24, 2);
    writeLE(out, 0, 4);
    writeLE(out, size, 4);
    writeLE(out, 2835, 4);
    writeLE(out, 2835, 4);
    writeLE(out, 0, 4);
    writeLE(out, 0, 4);
    std::vector<char> row(stride, 0);
    for (int y = cfg.height - 1; y >= 0; --y) {
        for (int x = 0; x < cfg.width; ++x) {
            const auto& pixel = image[static_cast<size_t>(y) * cfg.width + x];
            for (int c = 0; c < 3; ++c) row[3 * x + c] = static_cast<char>(pixel[2 - c]);
        }
        out.write(row.data(), row.size());
    }
    out.close();
    if (!out) throw std::runtime_error("Cannot write BMP output");
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 2) {
            std::cerr << "Usage: lab4.exe config.json\n";
            return 2;
        }
        winrt::init_apartment();
        const Config cfg = readConfig(fs::absolute(argv[1]));
        const DepthMap map = readDepthMap(cfg.depthMap);
        const Mesh mesh = triangulate(map, cfg.zScale);
        writeMesh(mesh, cfg);
        writeBmp(render(mesh, cfg), cfg);
        std::cout << "Map: " << map.width << " x " << map.height << "\nMesh: "
                  << mesh.points.size() << " vertices, " << mesh.triangles.size() << " triangles\n"
                  << "Bitmap: " << cfg.width << " x " << cfg.height << '\n';
        return 0;
    } catch (const winrt::hresult_error& error) {
        std::cerr << "JSON / Windows Runtime error: " << winrt::to_string(error.message()) << '\n';
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
    }
    return 1;
}
