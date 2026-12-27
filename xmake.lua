add_rules("mode.debug", "mode.release")

add_requires("imgui v1.92.9+b-docking", {
    configs = {
        sdl3_gpu = true,
        sdl3 = true,
        freetype = true,
    }
})

target("demo")
    set_kind("binary")
    add_files("src/*.cpp")
    set_languages("c++20")
    add_packages("imgui")
