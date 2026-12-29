#include "Installer/ModelGeometry.h"
#include "Installer/VehicleColours.h"
#include "Installer/TextureConverter.h"
#include "Installer/Installer.h"
#include <iostream>

using namespace stories;
using namespace stories::install;

int main(int argc, char** argv)
try
{
    Require(argc == 2 || argc == 3, "Usage: disc_model_test.exe <US ISO path> [model ID]");
    CISOReader disc(argv[1]);
    CResourceDirectory directory(disc);
    directory.Verify([] {});
    const auto game = disc.GameData();
    std::map<u32, tResourceEntry> meshes, textures;
    unsigned images = 0;
    for (const auto& e : directory.Entries())
    {
        if (e.type == eResourceType::Model)
            meshes.emplace(e.id, e);
        if (e.type != eResourceType::Texture)
            continue;
        textures.emplace(e.id, e);
        const auto txd = StreamDictionary(directory.Read(e));
        Require(Word(txd, 0) == 22 && Word(txd, 4) + 12 == txd.size(), "invalid TXD");
        images += Word(txd, 24) & 65535;
    }
    Require(textures.size() == 823 && images == 2748, "wrong US texture inventory");
    std::cout << "Indexed " << directory.Entries().size() << " resources, converted " << images << " textures"
              << std::endl;
    const fs::path out = "build/iso-models";
    auto write = [&](const std::string& name, const Bytes& bytes)
    {
        fs::create_directories(out);
        std::ofstream file(out / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        file.close();
        Require(file && Hash256(bytes) == Hash256(SmallFile(out / name)), "failed model readback");
    };
    CModelGeometry converter(game);
    unsigned done = 0, collisions = 0, complete = 0, vehicles = 0;
    for (auto& [id, mesh] : meshes)
    {
        if (argc == 3 && id != std::stoul(argv[2]))
            continue;
        const auto p = Word(game, Word(game, 60) + id * 4);
        if (!p || (game[p + 16] != 4 && game[p + 16] != 7 && game[p + 16] != 6))
            continue;
        const auto kind = game[p + 16];
        if (kind == 6)
            ++vehicles;
        std::cout << "Model " << id << " type=" << unsigned(kind) << std::flush;
        try
        {
            const auto tx = Word(game, p + 28) >> 16;
            const auto bytes = directory.Read(mesh);
            if (!CModelGeometry::HasGeometry(bytes, kind))
            {
                std::cout << " missing native geometry" << std::endl;
                continue;
            }
            auto result = converter.Convert(game, id, bytes, directory.Read(textures.at(tx)));
            std::cout << " wheel=" << result.wheelId << " dff=" << result.mesh.size()
                      << " txd=" << result.textures.size();
            for (const auto& name : result.missingTextures)
                std::cout << " missing=" << name;
            if (result.hasCollision)
                ++collisions;
            else if (kind == 6)
                std::cout << " unresolved collision";
            if (result.missingTextures.empty())
                ++complete;
            if (argc == 3 && (kind != 6 || result.hasCollision) && result.missingTextures.empty())
            {
                write(std::to_string(id) + ".dff", result.mesh);
                write(std::to_string(id) + ".txd", result.textures);
            }
            ++done;
        }
        catch (const std::exception& ex)
        {
            std::cout << " error=" << ex.what();
        }
        std::cout << std::endl;
    }
    std::cout << "Converted " << done << " clumps, " << complete << " complete diffuse texture sets, "
              << collisions << " collision models" << std::endl;
    return done == (argc == 3 ? 1u : 309u) && vehicles == collisions && done == complete ? 0 : 1;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << std::endl;
    return 1;
}
