#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/Effects/CPass.h"

using namespace WallpaperEngine::Render::Objects::Effects;

TEST_CASE ("Transparent RGB wrapper only renames the real fragment main") {
    const std::string original = "out vec4 out_FragColor;\n"
				 "void main() {\n"
				 "    out_FragColor = texture (g_Texture0, v_TexCoord);\n"
				 "}\n"
				 "// void main() in the preserved source comment\n";

    const auto wrapped = CPass::wrapZeroTransparentRgbFragment (original);
    CHECK (wrapped.find ("void lweLayerMain()") != std::string::npos);
    CHECK (wrapped.find ("// void main() in the preserved source comment") != std::string::npos);
    CHECK (wrapped.find ("out_FragColor.rgb *= step (0.0001, out_FragColor.a);") != std::string::npos);
    CHECK (wrapped.find ("void main () {\n    lweLayerMain ();") != std::string::npos);
}

TEST_CASE ("Transparent RGB wrapper leaves sources without a main untouched") {
    const std::string source = "float helper () { return 1.0; }\n";
    CHECK (CPass::wrapZeroTransparentRgbFragment (source) == source);
}

TEST_CASE ("Pass overrides bind only live secondary samplers") {
    CHECK_FALSE (CPass::needsTextureOverride (0, true));
    CHECK_FALSE (CPass::needsTextureOverride (1, false));
    CHECK (CPass::needsTextureOverride (1, true));
    CHECK (CPass::needsTextureOverride (7, true));
}
