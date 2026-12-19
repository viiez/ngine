// Variante von terrain.slang mit Ray Queries (R6.6): weiche Schatten der Sonne und indirektes Licht
// aus den Probes (lighting.slang). Der Renderer nimmt sie, wenn die GPU die Stufe Raytracing hat.
#define NGINE_RAY_QUERY 1
#include "terrain.slang"
