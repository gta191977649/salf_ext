#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    if (argc < 5 || (argc - 3) % 2 != 0)
    {
        std::cerr << "Usage: compile_shaders input.hlsl output.h profile entry [profile entry ...]\n";
        return 1;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::string source(std::istreambuf_iterator<char>{input}, {});
    if (source.empty())
        return 1;
    std::ofstream output(argv[2]);
    output << "#pragma once\n#include <windows.h>\nnamespace stories::shaders {\n";
    for (int arg = 3; arg < argc; arg += 2)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
        const char* profile = argv[arg];
        const char* entry = argv[arg + 1];
        auto hr = D3DCompile(source.data(), source.size(), argv[1], nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                             entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS, 0,
                             &code, &errors);
        if (errors)
            std::cerr << static_cast<const char*>(errors->GetBufferPointer());
        if (FAILED(hr))
            return 1;
        output << "inline constexpr DWORD " << entry << "[] = {\n";
        auto data = static_cast<const DWORD*>(code->GetBufferPointer());
        for (size_t i = 0; i < code->GetBufferSize() / sizeof(DWORD); ++i)
            output << "0x" << std::hex << data[i] << (i % 8 == 7 ? ",\n" : ", ");
        output << "\n};\n";
    }
    output << "}\n";
    output.close();
    return output ? 0 : 1;
}
