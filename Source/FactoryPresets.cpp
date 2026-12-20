#include "FactoryPresets.h"
#include "Params.h"

namespace stmb
{

void registerFactoryPresets (st::PresetManager& pm)
{
    pm.addFactoryPreset ("Init", "Basics", {});
}

} // namespace stmb
