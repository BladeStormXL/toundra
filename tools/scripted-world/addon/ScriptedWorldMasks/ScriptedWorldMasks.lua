-- What the picture shows, from the top, each row from the left:
-- 1. no mask; one, two and three masks; a mask in slices; the same without them; a turned mask; a masked one cut by a frame;
--    one mask on two textures; a mask that repeats; one that hides nothing beside it;
-- 2. sweeps: four angles, one across the top, one with soft ends, one cut by a frame, one turned, one on mirrored coordinates;
--    a cooldown of the client, and one that draws nothing with a swept texture in its place;
-- 3. grey 0, 0.25, 0.5, 1 and that of SetDesaturated; soft edges on the left and on all sides, on a cut one; sharp 0, 0.5, 1;
-- 4. twelve round icons, one mask each;
-- 5. all at once: slices, a turn, a gradient, masks, a parent with an alpha, cut; ADD; sub-levels;
--    a status bar and one that does not draw its bar, with a masked texture in its place; stock ones at the end.
local FOLDER = "Interface\\AddOns\\ScriptedWorldMasks\\"
local ICON = "Interface\\Icons\\Spell_Fire_FlameBolt"
local OTHER = "Interface\\Icons\\INV_Misc_Gem_Sapphire_02"
local LAST_PIXEL, REPEATS, ALL_SHOWS, NOTHING_SHOWS = 0, 1, 2, 3
local answers = {}
local root

local function Ask(name, ...)
    answers[#answers + 1] = _G[name] and _G[name](...) or "-"
end

local function Texture(parent, file, x, y, width, height, layer)
    local texture = parent:CreateTexture(nil, layer or "ARTWORK")
    texture:SetTexture(file)
    texture:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    texture:SetWidth(width)
    texture:SetHeight(height or width)
    return texture
end

local function Mask(file, x, y, width, height)
    return Texture(root, FOLDER .. file, x, y, width, height)
end

local function Masked(texture, ...)
    local list = {}

    for index = 1, select("#", ...) do
        list[#list + 1] = select(index, ...)
        list[#list + 1] = NOTHING_SHOWS
        list[#list + 1] = NOTHING_SHOWS
    end

    Ask("DrawingMasks", texture, #list / 3, unpack(list))
    return texture
end

local function Effect(texture, effect)
    Ask("DrawingEffect", texture, effect.grey or 0, effect.sharp or 0, effect.from or 0, effect.to or 1, effect.soft or 0,
        effect.left or 0, effect.top or 0, effect.right or 0, effect.bottom or 0)
    return texture
end

local function Turned(texture, turns)
    Ask("DrawingTurn", texture, turns, 0.5, 0.5)
    return texture
end

local function Box(texture, scale)
    Ask("DrawingPicture", texture, 0, 0.25, 0.25, 0.75, 0.75, 10, 10, 10, 10, scale or 1)
    return texture
end

local function Frame(x, y, width, height, isClipping)
    local frame = CreateFrame("Frame", nil, root)
    frame:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    frame:SetWidth(width)
    frame:SetHeight(height)

    if isClipping then
        Ask("DrawingClip", frame, 3)
    end

    return frame
end

local function MaskRow(y)
    Texture(root, ICON, 20, y, 64)
    Masked(Texture(root, ICON, 100, y, 64), Mask("Round", 100, y, 64))
    Masked(Texture(root, ICON, 180, y, 64), Mask("Round", 180, y, 64), Mask("Ramp", 180, y, 64))
    Masked(Texture(root, ICON, 260, y, 64), Mask("Round", 260, y, 64), Mask("Ramp", 260, y, 64), Mask("Round", 276, y - 16, 64))
    Masked(Texture(root, ICON, 340, y, 130, 64), Box(Mask("Box", 340, y, 130, 64)))
    local plain = Mask("Box", 485, y, 100, 64)
    plain:SetTexCoord(0.25, 0.75, 0.25, 0.75)
    Masked(Texture(root, ICON, 485, y, 100, 64), plain)
    Masked(Texture(root, ICON, 600, y, 64), Turned(Box(Mask("Box", 608, y + 8, 48)), 0.125))
    Masked(Texture(Frame(690, y + 10, 40, 40, true), ICON, 680, y, 64), Mask("Round", 680, y, 64))
    local shared = Mask("Round", 750, y, 64)
    Masked(Texture(root, ICON, 750, y, 31, 64), shared)
    Masked(Texture(root, OTHER, 783, y, 31, 64), shared)
    Ask("DrawingMasks", Texture(root, ICON, 830, y, 64), 1, Mask("Round", 830, y, 16), REPEATS, REPEATS)
    Ask("DrawingMasks", Texture(root, ICON, 910, y, 64), 1, Mask("Ramp", 926, y + 16, 32), ALL_SHOWS, ALL_SHOWS)
end

local function SweepRow(y)
    for index, sweep in ipairs({ { 0, 0.1 }, { 0, 0.35 }, { 0.3, 0.6 }, { 0.25, 0.95 }, { 0.9, 0.1 }, { 0.1, 0.6, 0.1 } }) do
        Effect(Texture(root, ICON, 20 + (index - 1) * 74, y, 64), { from = sweep[1], to = sweep[2], soft = sweep[3] })
    end

    Effect(Texture(Frame(464, y, 40, 64, true), ICON, 464, y, 64), { from = 0.1, to = 0.75 })
    Turned(Effect(Texture(root, ICON, 560, y, 64), { from = 0, to = 0.35 }), 0.125)
    local mirrored = Texture(root, ICON, 650, y, 64)
    mirrored:SetTexCoord(1, 0, 0, 1)
    Effect(mirrored, { from = 0, to = 0.35 })

    for index = 1, 2 do
        local x = 740 + (index - 1) * 80
        Texture(root, OTHER, x, y, 64, 64, "BORDER")
        local cooldown = CreateFrame("Cooldown", nil, root)
        cooldown:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
        cooldown:SetWidth(64)
        cooldown:SetHeight(64)
        cooldown:SetCooldown(GetTime() - 30, 300)

        if index == 2 then
            Ask("DrawingOwn", cooldown, 0)
            local shade = Texture(cooldown, "Interface\\Buttons\\WHITE8X8", x, y, 64)
            shade:SetVertexColor(0, 0, 0, 0.7)
            local start = GetTime() - 30
            Ask("DrawingEffect", shade, 0, 0, 0.1, 1, 0, 0, 0, 0, 0)
            cooldown:SetScript("OnUpdate", function()
                if DrawingEffect then
                    DrawingEffect(shade, 0, 0, math.min((GetTime() - start) / 300, 1), 1, 0, 0, 0, 0, 0)
                end
            end)
        end
    end
end

local function EffectRow(y)
    for index, grey in ipairs({ 0, 0.25, 0.5, 1 }) do
        Effect(Texture(root, ICON, 20 + (index - 1) * 74, y, 64), { grey = grey })
    end

    Texture(root, ICON, 316, y, 64):SetDesaturated(1)
    Effect(Texture(root, ICON, 390, y, 64), { left = 32 })
    Effect(Texture(root, ICON, 464, y, 64), { left = 12, top = 12, right = 12, bottom = 12 })
    Effect(Texture(Frame(538, y, 40, 64, true), ICON, 538, y, 64), { left = 12, top = 12, right = 12, bottom = 12 })

    for index, sharp in ipairs({ 0, 0.5, 1 }) do
        local texture = Texture(root, FOLDER .. "Pixels", 612 + (index - 1) * 84, y, 74.3, 64)
        texture:SetTexCoord(0, 0.125, 0, 0.125)
        Effect(texture, { sharp = sharp })
    end

    local stock = Texture(root, FOLDER .. "Pixels", 864, y, 74.3, 64)
    stock:SetTexCoord(0, 0.125, 0, 0.125)
end

local function RoundRow(y)
    for index = 1, 12 do
        local x = 20 + (index - 1) * 80
        Masked(Texture(root, ICON, x, y, 64), Mask("Round", x, y, 64))
    end
end

local function TogetherRow(y)
    local parent = Frame(20, y, 130, 90, true)
    parent:SetAlpha(0.8)
    local all = Turned(Box(Texture(parent, FOLDER .. "Box", 30, y + 10, 130, 70)), 0.04)
    all:SetGradientAlpha("HORIZONTAL", 1, 0.8, 0, 1, 0, 0.8, 1, 1)
    Effect(Masked(all, Mask("Round", 20, y, 90)), { grey = 0.3 })
    local added = Texture(root, ICON, 170, y, 64)
    Texture(root, OTHER, 170, y, 64, 64, "BORDER")
    added:SetBlendMode("ADD")
    Masked(added, Mask("Round", 170, y, 64))

    -- The second is above the first by its number, though both are round and of other files.
    local first = Masked(Texture(root, ICON, 250, y, 64), Mask("Round", 250, y, 64))
    local second = Masked(Texture(root, OTHER, 280, y, 64), Mask("Round", 280, y, 64))
    Ask("DrawingSubLevel", first, 1)
    Ask("DrawingSubLevel", second, 2)
    local third = Masked(Texture(root, ICON, 360, y, 64), Mask("Round", 360, y, 64))
    local fourth = Masked(Texture(root, OTHER, 390, y, 64), Mask("Round", 390, y, 64))
    Ask("DrawingSubLevel", third, 2)
    Ask("DrawingSubLevel", fourth, 1)

    for index = 1, 2 do
        local bar = CreateFrame("StatusBar", nil, root)
        bar:SetPoint("TOPLEFT", root, "TOPLEFT", 480, -(y + (index - 1) * 34))
        bar:SetWidth(200)
        bar:SetHeight(26)
        bar:SetStatusBarTexture("Interface\\TargetingFrame\\UI-StatusBar")
        bar:SetStatusBarColor(0, 0.8, 0)
        bar:SetMinMaxValues(0, 10)
        bar:SetValue(6)

        if index == 2 then
            Ask("DrawingOwn", bar, 0)
            local shown = Texture(bar, "Interface\\TargetingFrame\\UI-StatusBar", 480, y + 34, 120, 26)
            shown:SetVertexColor(0.9, 0.3, 0)
            Masked(shown, Box(Mask("Box", 480, y + 34, 200, 26)))
        end
    end

    Texture(root, ICON, 710, y, 64)
    Texture(root, OTHER, 784, y, 64)
    local text = root:CreateFontString(nil, "ARTWORK")
    text:SetFont("Fonts\\FRIZQT__.TTF", 12)
    text:SetWidth(960)
    text:SetPoint("TOPLEFT", root, "TOPLEFT", 20, -(y + 110))
    text:SetText((DrawingCan and DrawingCan() or "-") .. " answers " .. table.concat(answers, ""))
end

root = CreateFrame("Frame", "ScriptedWorldMasks", UIParent)
root:SetAllPoints(UIParent)
root:SetFrameStrata("DIALOG")
root:RegisterEvent("PLAYER_ENTERING_WORLD")
root:SetScript("OnEvent", function(self)
    self:UnregisterEvent("PLAYER_ENTERING_WORLD")
    local back = self:CreateTexture(nil, "BACKGROUND")
    back:SetTexture(0.1, 0.1, 0.16, 1)
    back:SetPoint("TOPLEFT", self, "TOPLEFT", 0, 0)
    back:SetWidth(1024)
    back:SetHeight(560)
    MaskRow(30)
    SweepRow(120)
    EffectRow(210)
    RoundRow(300)
    TogetherRow(390)
end)
