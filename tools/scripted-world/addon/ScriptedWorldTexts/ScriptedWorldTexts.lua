-- What the picture shows, from the top.
-- Lines: the same text as it is, with one line at most, two, and three; then one with an icon and a link, with two.
-- Size: a text of 14 at a scale of 0.75, 1, 1.5 and 2, each above the same letters of a font of that size: both look the same.
-- Fade: after ten letters over ten; with colours and an icon; in a frame of half the alpha; a gradient of the client.
-- Alpha: three icons and a text in a frame of a third of the alpha: the second icon and the text have their own.
-- Windows: two that overlap, as the client draws them, and as one piece each.
-- Pixels: thin lines and cells side by side, as they are above, on whole pixels below.
-- Regions: an icon at a scale of 0.5, 1 and 2, twelve units from the left and the top of its box at scale 1, a text anchored to it.
local ICON = "Interface\\Icons\\Spell_Fire_FlameBolt"
local OTHER = "Interface\\Icons\\INV_Misc_Gem_Sapphire_02"
local WHITE = "Interface\\Buttons\\WHITE8X8"
local FONT = "Fonts\\FRIZQT__.TTF"
local OWN_ALPHA, FLAT, WHOLE_PIXELS = 1, 2, 4
local NO_FADE = -1
local LONG = "A text of many words goes on for more lines than its place has, and the last one that is shown ends with points."
local answers = {}

local function Ask(name, ...)
    answers[#answers + 1] = _G[name] and _G[name](...) or "-"
end

local function Place(region, parent, x, y, width, height)
    region:SetPoint("TOPLEFT", parent, "TOPLEFT", x, -y)
    region:SetWidth(width)
    region:SetHeight(height or width)
    return region
end

local function Texture(parent, file, x, y, width, height, layer)
    local texture = Place(parent:CreateTexture(nil, layer or "ARTWORK"), parent, x, y, width, height)
    texture:SetTexture(file)
    return texture
end

local function Text(parent, x, y, size, words, width)
    local text = parent:CreateFontString(nil, "OVERLAY")
    text:SetFont(FONT, size)
    text:SetPoint("TOPLEFT", parent, "TOPLEFT", x, -y)
    text:SetJustifyH("LEFT")
    text:SetWidth(width or 0)
    text:SetText(words)
    return text
end

local function Lines(parent)
    for index = 0, 3 do
        local text = Text(parent, 10 + index * 200, 10, 12, LONG, 185)
        text:SetShadowColor(0, 0, 0, 1)
        text:SetShadowOffset(1, -1)

        if index > 0 then
            Ask("DrawingText", text, index, 1, NO_FADE, 0)
        end
    end

    local words = "|cffffd100Gold|r, |T" .. OTHER .. ":14|t an icon and |cff71d5ff|Hspell:133|h[a link that is too long]|h|r for two lines"
    Ask("DrawingText", Text(parent, 810, 10, 12, words, 160), 2, 1, NO_FADE, 0)
end

local function Sizes(parent)
    local x = 10

    for _, scale in ipairs({ 0.75, 1, 1.5, 2 }) do
        Ask("DrawingText", Text(parent, x, 100, 14, "Sharp letters"), 0, scale, NO_FADE, 0)
        Text(parent, x, 130, 14 * scale, "Sharp letters")
        x = x + 40 + 90 * scale
    end
end

local function Fades(parent)
    local words = "abcdefghijklmnopqrstuvwxyz"
    Ask("DrawingText", Text(parent, 640, 100, 14, words), 0, 1, 10, 10)
    Ask("DrawingText", Text(parent, 640, 120, 14, "abcdef|cffffd100ghijkl|r|T" .. OTHER .. ":14|tmnop|T" .. ICON .. ":14|tqrstuvwxyz"), 0, 1, 10, 10)
    local half = Place(CreateFrame("Frame", nil, parent), parent, 640, 140, 300, 20)
    half:SetAlpha(0.5)
    Ask("DrawingText", Text(half, 0, 0, 14, words), 0, 1, 10, 10)
    Text(parent, 840, 100, 14, words):SetAlphaGradient(10, 20)
end

local function Alphas(parent)
    local faded = Place(CreateFrame("Frame", nil, parent), parent, 10, 180, 300, 50)
    faded:SetAlpha(0.33)
    Texture(faded, ICON, 0, 0, 40)
    Ask("DrawingLook", Texture(faded, ICON, 50, 0, 40), OWN_ALPHA)
    Texture(faded, ICON, 100, 0, 40)
    Text(faded, 150, 0, 14, "of its frame")
    Ask("DrawingLook", Text(faded, 150, 20, 14, "of its own"), OWN_ALPHA)
end

local function Window(parent, x, y, red, blue, look)
    local window = Place(CreateFrame("Frame", nil, parent), parent, x, y, 150, 90)
    window:SetFrameLevel(parent:GetFrameLevel() + 1)
    window:SetBackdrop({ bgFile = WHITE, edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border", edgeSize = 14, insets = { left = 3, right = 3, top = 3, bottom = 3 } })
    window:SetBackdropColor(red, 0.15, blue, 1)
    Text(window, 10, 8, 12, "A window")

    for index = 0, 2 do
        local button = Place(CreateFrame("Frame", nil, window), window, 10 + index * 45, 30, 40)
        button:SetFrameLevel(window:GetFrameLevel() + 2)
        Texture(button, index == 1 and OTHER or ICON, 0, 0, 40)
        Text(button, 4, 24, 12, tostring(index + 1))
    end

    if look then
        Ask("DrawingLook", window, look)
    end
end

local function Windows(parent)
    Window(parent, 330, 180, 0.4, 0.1)
    Window(parent, 400, 215, 0.1, 0.4)
    Window(parent, 640, 180, 0.4, 0.1, FLAT)
    Window(parent, 710, 215, 0.1, 0.4, FLAT)
end

local function Pixels(parent)
    for row = 0, 1 do
        local y = 330 + row * 50.3
        local regions = {}

        for index = 0, 29 do
            regions[#regions + 1] = Texture(parent, WHITE, 10 + index * 5.37, y, 1, 40.6)
        end

        for index = 0, 9 do
            local across = Texture(parent, WHITE, 190, y + index * 4.27, 80.4, 1)
            regions[#regions + 1] = across
            local cell = Texture(parent, WHITE, 290 + index * 11.43, y, 11.43, 40.6)
            cell:SetVertexColor(index % 2, 0.5, 1 - index % 2, 0.6)
            regions[#regions + 1] = cell
        end

        for _, region in ipairs(row == 1 and regions or {}) do
            Ask("DrawingLook", region, WHOLE_PIXELS)
        end
    end
end

local function Regions(parent)
    for index, scale in ipairs({ 0.5, 1, 2 }) do
        local box = Place(CreateFrame("Frame", nil, parent), parent, 440 + index * 130, 330, 120, 100)
        Texture(box, WHITE, 0, 0, 120, 100, "BACKGROUND"):SetVertexColor(0.2, 0.25, 0.2)
        local icon = Texture(box, ICON, 12, 12, 32)
        Ask("DrawingScale", icon, scale)
        local text = Text(box, 0, 0, 12, "x " .. scale)
        text:ClearAllPoints()
        text:SetPoint("TOPLEFT", icon, "BOTTOMLEFT", 0, -2)
        Ask("DrawingScale", text, scale)
    end
end

local root = CreateFrame("Frame", "ScriptedWorldTexts", UIParent)
root:SetAllPoints(UIParent)
root:SetFrameStrata("DIALOG")
root:RegisterEvent("PLAYER_ENTERING_WORLD")
root:SetScript("OnEvent", function(self)
    self:UnregisterEvent("PLAYER_ENTERING_WORLD")
    Texture(self, WHITE, 0, 0, 1100, 470, "BACKGROUND"):SetVertexColor(0.1, 0.1, 0.16)
    Lines(self)
    Sizes(self)
    Fades(self)
    Alphas(self)
    Windows(self)
    Pixels(self)
    Regions(self)
    Text(self, 10, 450, 10, "answers " .. table.concat(answers, ""))
end)
