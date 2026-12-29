#!/usr/bin/env python3
"""Tests für die Prüfung der Abhängigkeiten in generate.py (CI, „Test tools“)."""

import os
import tempfile
import unittest

import generate

LAYER_OF = {"core": "Core", "voxel": "Daten", "world": "Welt", "scene": "Welt", "render": "Laufzeit"}


def errors(edges, links=None):
    """Prüft Importe [(von, nach)]; ohne `links` gibt CMake dasselbe an."""
    imports = {n: {} for n in LAYER_OF}
    for source, target in edges:
        imports[source][target] = f"engine/{source}/{source}.cppm"
    declared = {n: set() for n in LAYER_OF}
    for source, target in edges if links is None else links:
        declared[source].add(target)
    return generate.dependency_errors(declared, imports, LAYER_OF)


class DependencyErrors(unittest.TestCase):
    def test_downwards_and_within_a_layer_is_fine(self):
        self.assertEqual(errors([("render", "scene"), ("scene", "world"), ("render", "core")]), [])

    def test_upwards(self):
        self.assertEqual(
            errors([("voxel", "world")]),
            ["engine/voxel/voxel.cppm: voxel (Daten) must not use world from the higher layer Welt"],
        )

    def test_import_missing_in_cmake(self):
        self.assertEqual(
            errors([("render", "voxel")], links=[]),
            [
                "engine/render/render.cppm: imports ngine.voxel, "
                "but engine/render/CMakeLists.txt does not link ngine::voxel"
            ],
        )

    def test_link_without_import(self):
        self.assertEqual(
            errors([], links=[("render", "voxel")]),
            [
                "engine/render/CMakeLists.txt: links ngine::voxel, "
                "but nothing in engine/render/ imports ngine.voxel"
            ],
        )

    def test_unknown_module(self):
        self.assertEqual(errors([("render", "tree")]), ["engine/render/render.cppm: ngine.tree is not a module of the engine"])

    def test_cycle_within_a_layer(self):
        found = errors([("world", "scene"), ("scene", "world")])
        self.assertEqual(len(found), 1)
        self.assertIn("Modules depend on each other", found[0])


class ReadingFiles(unittest.TestCase):
    def test_imports_and_links_of_a_folder(self):
        with tempfile.TemporaryDirectory() as root:
            folder = os.path.join(root, "render")
            os.mkdir(folder)
            with open(os.path.join(folder, "render.cppm"), "w", encoding="utf-8") as f:
                f.write(
                    "module;\n#include <ngine/profile.hpp>\nexport module ngine.render;\nexport import :pass;\n"
                    "export import ngine.world;\nimport ngine.voxel;\n// import ngine.audio;\n"
                )
            with open(os.path.join(folder, "CMakeLists.txt"), "w", encoding="utf-8") as f:
                f.write(
                    "add_library(ngine::render ALIAS ngine_render)\n# target_link_libraries(ngine_render ngine::audio)\n"
                    "target_link_libraries(ngine_render PUBLIC ngine::world\n    PRIVATE ngine::voxel volk::volk)\n"
                )
            self.assertEqual(set(generate.imports_in(folder)), {"profile", "world", "voxel"})
            self.assertEqual(generate.links_in(folder), {"world": "PUBLIC", "voxel": "PRIVATE"})


if __name__ == "__main__":
    unittest.main()
