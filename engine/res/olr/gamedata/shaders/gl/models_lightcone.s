-- OLR legacy light cone: a forward additive effect, not a lit opaque model.
function normal(shader, t_base, t_second, t_detail)
    local pixel = "base_lplanes"
    -- This exact legacy DDS stores its intensity only in alpha (RGB is zero).
    -- Do not reinterpret other cone textures: they carry their own RGB color.
    if t_base == "lights\\lights_cone" or t_base == "lights/lights_cone" then
        pixel = "olr_lightcone_mask"
    end
    shader:begin("model_def_lplanes", pixel)
        :fog(false)
        :zb(true, false)
        :blend(true, blend.srcalpha, blend.one)
        :aref(true, 0)
        :sorting(2, true)
    shader:sampler("s_base"):texture(t_base)
end
