-- What the picture shows, the rectangle of each texture in grey behind it:
-- 1. a diamond; the same turned by an eighth; with a gradient from the left to the right; cut by a frame to its right half;
-- 2. a diamond of two halves, one above the other; an icon that leans; the same turned; an icon with borders, whose corners stay at rest.
local WIDTH, HEIGHT = 160, 100
local ICON = "Interface\\Icons\\INV_Misc_QuestionMark"
-- The upper left, lower left, upper right and lower right corner, each to the middle of a side: x to the right, y up.
local DIAMOND = { WIDTH / 2, 0, 0, HEIGHT / 2, 0, -HEIGHT / 2, -WIDTH / 2, 0 }
local LEANING = { 40, 0, -20, 0, 40, 0, -20, 0 }
local answers = {}
local root

local function Ask(name, ...)
    answers[#answers + 1] = _G[name] and _G[name](...) or "-"
end

local function Place(texture, x, y, width, height)
    texture:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    texture:SetWidth(width)
    texture:SetHeight(height)
    return texture
end

local function Texture(parent, x, y, corners, icon, width, height)
    width, height = width or WIDTH, height or HEIGHT
    Place(root:CreateTexture(nil, "BORDER"), x, y, width, height):SetTexture(0.25, 0.25, 0.25, 1)
    local texture = Place(parent:CreateTexture(nil, "ARTWORK"), x, y, width, height)

    if icon then
        texture:SetTexture(icon)
    else
        texture:SetTexture(1, 0.8, 0.2, 1)
    end

    Ask("DrawingCorners", texture, unpack(corners))
    return texture
end

local function Show()
    Texture(root, 30, 60, DIAMOND)
    Ask("DrawingTurn", Texture(root, 230, 60, DIAMOND), 0.125, 0.5, 0.5)
    Texture(root, 430, 60, DIAMOND):SetGradientAlpha("HORIZONTAL", 1, 0, 0, 1, 0, 0.4, 1, 1)

    local window = CreateFrame("Frame", nil, root)
    Place(window, 710, 40, 140, 140)
    Ask("DrawingClip", window, 3)
    Texture(window, 630, 60, DIAMOND)

    -- Each half is a triangle: two of its corners meet.
    Texture(root, 30, 240, { WIDTH / 2, 0, 0, 0, -WIDTH / 2, 0, 0, 0 }, nil, WIDTH, HEIGHT / 2)
    Texture(root, 30, 240 + HEIGHT / 2, { 0, 0, WIDTH / 2, 0, 0, 0, -WIDTH / 2, 0 }, nil, WIDTH, HEIGHT / 2):SetVertexColor(0.4, 0.6, 1)
    Texture(root, 260, 240, LEANING, ICON, 100, 100)
    Ask("DrawingTurn", Texture(root, 460, 240, LEANING, ICON, 100, 100), 0.125, 0.5, 0.5)
    Ask("DrawingPicture", Texture(root, 660, 240, LEANING, ICON, 100, 100), 0, 0, 0, 1, 1, 8, 8, 8, 8, 1)

    local text = root:CreateFontString(nil, "ARTWORK")
    text:SetFont("Fonts\\FRIZQT__.TTF", 14)
    text:SetPoint("TOPLEFT", root, "TOPLEFT", 30, -380)
    text:SetText("answers " .. table.concat(answers, ""))
end

root = CreateFrame("Frame", "ScriptedWorldCorners", UIParent)
root:SetAllPoints(UIParent)
root:SetFrameStrata("DIALOG")
root:RegisterEvent("PLAYER_ENTERING_WORLD")
root:SetScript("OnEvent", function(self)
    self:UnregisterEvent("PLAYER_ENTERING_WORLD")
    local back = self:CreateTexture(nil, "BACKGROUND")
    back:SetTexture(0, 0, 0, 1)
    back:SetAllPoints(self)
    Show()
end)
