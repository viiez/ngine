// Voxel-Terrain in der Welt: die Komponente Terrain mit Streaming, Bearbeiten und Deltas neben der
// Szene (:component), die Materialtabelle (:materials) und Pflanzen und Gras (:vegetation). Chunks,
// Netze und Generator kommen aus ngine.voxel, das die Welt nicht kennt.
export module ngine.terrain;

// Wer Terrain nutzt, arbeitet mit Chunks und Entities.
export import ngine.voxel;
export import ngine.world;

export import :component;
export import :materials;
export import :vegetation;
