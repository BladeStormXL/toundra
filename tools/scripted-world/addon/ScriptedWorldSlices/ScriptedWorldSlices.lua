-- What the picture shows, from the top:
-- 1. slices at three sizes, the last ones smaller than their borders, and one at the size of the file beside the stock one;
-- 2. borders with repeated pieces, a repeated part, a mirrored one, a mirrored and repeated one, a stock part stretched;
-- 3. turned: a part, slices, slices with repeated pieces, and two that got their size before and after the turn;
-- 4. one of each cut by a frame;
-- 5. a gradient over a stock texture, over slices, over turned slices.
local SHEET = "Interface\\AddOns\\ScriptedWorldSlices\\Sheet"
local FIRST, LAST = 0.25, 0.75
local answers = {}
local root

local function Ask(name, ...)
    answers[#answers + 1] = _G[name] and _G[name](...) or "-"
end

local function Texture(parent, x, y, width, height)
    local texture = parent:CreateTexture(nil, "ARTWORK")
    texture:SetTexture(SHEET)
    texture:SetTexCoord(FIRST, LAST, FIRST, LAST)
    texture:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    texture:SetWidth(width)
    texture:SetHeight(height)
    return texture
end

local function Slices(texture, scale, flags, isMirrored)
    local left, right = FIRST, LAST

    if isMirrored then
        left, right = right, left
    end

    Ask("DrawingPicture", texture, flags or 0, left, FIRST, right, LAST, 8, 8, 8, 8, scale or 1)
    return texture
end

local function Part(texture, scale, flags, isMirrored)
    local left, right = FIRST, LAST

    if isMirrored then
        left, right = right, left
    end

    Ask("DrawingPicture", texture, flags or 0, left, FIRST, right, LAST, 0, 0, 0, 0, scale or 1)
    return texture
end

local function Turned(texture, turns, x, y)
    Ask("DrawingTurn", texture, turns, x or 0.5, y or 0.5)
    return texture
end

local function Clipping(x, y, width, height)
    local frame = CreateFrame("Frame", nil, root)
    frame:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    frame:SetWidth(width)
    frame:SetHeight(height)
    Ask("DrawingClip", frame, 3)
    return frame
end

local function Show()
    -- 1
    Slices(Texture(root, 20, 20, 220, 100), 1)
    Slices(Texture(root, 260, 20, 90, 50), 2)
    Slices(Texture(root, 370, 20, 10, 60), 1)
    Slices(Texture(root, 390, 20, 12, 12), 1)
    Slices(Texture(root, 410, 20, 60, 9), 1)
    Slices(Texture(root, 490, 20, 32, 32), 1)
    Texture(root, 530, 20, 32, 32)
    Slices(Texture(root, 490, 60, 96, 96), 3)
    Texture(root, 600, 60, 96, 96)

    -- 2
    Slices(Texture(root, 20, 170, 220, 90), 1, 3)
    Part(Texture(root, 260, 170, 110, 80), 1, 3)
    Slices(Texture(root, 390, 170, 110, 80), 1.5, 0, true)
    Part(Texture(root, 520, 170, 110, 80), 0.7, 3, true)
    Texture(root, 650, 170, 110, 80)

    -- 3
    Turned(Part(Texture(root, 40, 300, 80, 80)), 0.125)
    Turned(Slices(Texture(root, 170, 300, 160, 70)), 0.07)
    Turned(Slices(Texture(root, 370, 300, 110, 90), 1.3, 3), 0.61)

    -- Whole pixels apart, so that both fall on the pixels in the same way.
    local height = tonumber((GetCVar("gxResolution"):match("x(%d+)")))
    local pixel = 768 / height / root:GetEffectiveScale()
    local before = Turned(Slices(Texture(root, 540 * pixel, 300 * pixel, 20, 20)), 0.09, 0.2, 0.7)
    before:SetWidth(100)
    before:SetHeight(60)
    local after = Texture(root, 700 * pixel, 300 * pixel, 100, 60)
    Turned(Slices(after), 0.09, 0.2, 0.7)

    -- 4
    Slices(Texture(Clipping(24, 423, 80, 50), 20, 420, 120, 70))
    Part(Texture(Clipping(170, 430, 80, 50), 150, 420, 120, 70), 1, 3)
    Slices(Texture(Clipping(300, 430, 96, 56), 280, 420, 120, 70), 1, 0, true)
    Turned(Part(Texture(Clipping(430, 430, 80, 50), 430, 415, 80, 80)), 0.125)
    Turned(Slices(Texture(Clipping(560, 430, 60, 70), 540, 420, 120, 70)), 0.07)

    -- 5
    for index, x in ipairs({ 20, 170, 330 }) do
        local texture = Texture(root, x, 520, 130, 60)
        texture:SetGradientAlpha("HORIZONTAL", 1, 1, 1, 1, 1, 0.2, 0.2, 0.2)

        if index > 1 then
            Slices(texture)
        end

        if index > 2 then
            Turned(texture, 0.05)
        end
    end

    local text = root:CreateFontString(nil, "ARTWORK")
    text:SetFont("Fonts\\FRIZQT__.TTF", 14)
    text:SetPoint("TOPLEFT", root, "TOPLEFT", 490, -540)
    text:SetText("answers " .. table.concat(answers, ""))
end

root = CreateFrame("Frame", "ScriptedWorldSlices", UIParent)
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
