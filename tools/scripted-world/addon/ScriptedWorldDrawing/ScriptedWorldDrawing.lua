-- What the picture shows, from the top: a list cut to its frame that holds a second one, cut again, with a turned
-- picture, a gradient, a large text, the character of the player, a cooldown and a ScrollFrame, all of them over an
-- edge; then three pictures of one layer over each other, with a text between two of them.
local answers = {}
local models = {}

local function Ask(isAsked, name, ...)
    if isAsked and _G[name] then
        answers[#answers + 1] = _G[name](...)
    end
end

local function Box(name, parent, x, y, width, height, red, green, blue)
    local frame = CreateFrame("Frame", name, parent)
    frame:SetPoint("TOPLEFT", ScriptedWorldDrawing, "TOPLEFT", x, -y)
    frame:SetWidth(width)
    frame:SetHeight(height)

    local back = frame:CreateTexture(nil, "BACKGROUND")
    back:SetTexture(red, green, blue, 0.6)
    back:SetAllPoints(frame)
    return frame
end

local function Picture(parent, file, x, y, width, height)
    local texture = parent:CreateTexture(nil, "ARTWORK")
    texture:SetTexture(file)
    texture:SetPoint("TOPLEFT", parent, "TOPLEFT", x, -y)
    texture:SetWidth(width)
    texture:SetHeight(height)
    return texture
end

local function Text(parent, text, size, x, y)
    local string = parent:CreateFontString(nil, "ARTWORK")
    string:SetFont("Fonts\\FRIZQT__.TTF", size, "OUTLINE")
    string:SetShadowOffset(3, -3)
    string:SetShadowColor(0, 0, 1, 1)
    string:SetPoint("TOPLEFT", parent, "TOPLEFT", x, -y)
    string:SetText(text)
    return string
end

local function Window(name, left, isAsked)
    local list = Box(name .. "List", ScriptedWorldDrawing, left, 60, 380, 330, 0.1, 0.1, 0.4)
    local held = CreateFrame("Frame", nil, list)
    held:SetAllPoints(list)

    -- Turned by an eighth, for as long as the picture takes, over the left edge.
    local turned = Picture(held, "Interface\\Icons\\INV_Misc_Map_01", -30, 20, 90, 90)
    local group = turned:CreateAnimationGroup()
    local turn = group:CreateAnimation("Rotation")
    turn:SetDegrees(45)
    turn:SetDuration(0.01)
    turn:SetEndDelay(3600)
    group:Play()

    -- Over the top and the right edge.
    local gradient = Picture(held, "Interface\\Buttons\\WHITE8X8", 300, -20, 130, 60)
    gradient:SetGradientAlpha("HORIZONTAL", 1, 0, 0, 1, 0, 1, 0, 0.2)
    Text(held, "Mitten im Buchstaben", 34, 150, 300)
    Text(held, "links", 40, -38, 200)

    local model = CreateFrame("PlayerModel", nil, held)
    model:SetPoint("TOPLEFT", list, "TOPLEFT", 270, -60)
    model:SetWidth(180)
    model:SetHeight(180)
    models[#models + 1] = model

    -- The second list goes over the bottom of the first one, and what it holds over its own edges.
    local inner = Box(name .. "Inner", held, left + 90, 200, 160, 220, 0.4, 0.1, 0.1)
    local innerHeld = CreateFrame("Frame", nil, inner)
    innerHeld:SetAllPoints(inner)
    Picture(innerHeld, "Interface\\Icons\\Spell_Nature_Lightning", -32, -32, 64, 64)
    Picture(innerHeld, "Interface\\Icons\\Spell_Fire_Fire", 128, 60, 64, 64)
    Text(innerHeld, "Zeile in der Zeile", 24, 10, 40)

    local cooling = CreateFrame("Frame", nil, innerHeld)
    cooling:SetPoint("TOPLEFT", inner, "TOPLEFT", -24, -90)
    cooling:SetWidth(64)
    cooling:SetHeight(64)
    Picture(cooling, "Interface\\Icons\\Spell_Frost_FrostNova", 0, 0, 64, 64)
    local cooldown = CreateFrame("Cooldown", nil, cooling)
    cooldown:SetAllPoints(cooling)
    cooldown:SetCooldown(GetTime() - 1200, 3600)

    local scroll = CreateFrame("ScrollFrame", nil, innerHeld)
    scroll:SetPoint("TOPLEFT", inner, "TOPLEFT", 50, -160)
    scroll:SetWidth(180)
    scroll:SetHeight(60)
    local child = CreateFrame("Frame", nil, scroll)
    child:SetWidth(200)
    child:SetHeight(100)
    scroll:SetScrollChild(child)
    Picture(child, "Interface\\Icons\\INV_Sword_04", 10, -10, 64, 64)
    Text(child, "ScrollFrame", 22, 60, 10)

    -- A shape wholly inside, which has to look the same on both sides.
    Picture(held, "Interface\\Icons\\INV_Misc_Book_09", 100, 60, 48, 48)
    Text(held, "ganz innen", 18, 100, 112)

    Ask(isAsked, "DrawingClip", list, 7)
    Ask(isAsked, "DrawingClip", inner, 1)

    -- The order the pictures are asked for in: map, book, text, sword.
    local art = Box(name .. "Art", ScriptedWorldDrawing, left, 480, 380, 120, 0.1, 0.3, 0.1)
    local sword = Picture(art, "Interface\\Icons\\INV_Sword_04", 110, 25, 80, 80)
    local text = Text(art, "zwischen zwei Bildern", 26, 20, 50)
    local book = Picture(art, "Interface\\Icons\\INV_Misc_Book_09", 60, 15, 80, 80)
    local map = Picture(art, "Interface\\Icons\\INV_Misc_Map_01", 10, 5, 80, 80)
    Ask(isAsked, "DrawingSubLevel", map, -2)
    Ask(isAsked, "DrawingSubLevel", book, -1)
    Ask(isAsked, "DrawingSubLevel", text, 1)
    Ask(isAsked, "DrawingSubLevel", sword, 2)

    -- A frame made first and put above the one made after it, by a level the scripts cannot reach in one step.
    local above = Box(name .. "Above", ScriptedWorldDrawing, left + 230, 500, 60, 60, 1, 1, 0)
    local below = Box(name .. "Below", ScriptedWorldDrawing, left + 260, 520, 60, 60, 0, 1, 1)
    below:SetFrameLevel(above:GetFrameLevel() + 20)
    Ask(isAsked, "DrawingLevel", above, 9000, 0)
end

local root = CreateFrame("Frame", "ScriptedWorldDrawing", UIParent)
root:SetAllPoints(UIParent)
root:SetFrameStrata("DIALOG")
root:RegisterEvent("PLAYER_ENTERING_WORLD")
root:SetScript("OnEvent", function(self)
    self:UnregisterEvent("PLAYER_ENTERING_WORLD")
    Window("ScriptedWorldDrawingAsked", 30, true)
    Window("ScriptedWorldDrawingStock", 470, false)
    Text(self, (DrawingClip and "table: can " .. DrawingCan() or "no table") .. ", answers " .. table.concat(answers, " "), 16, 30, 620)

    -- The character is not there yet at the first frames.
    local left = 5
    self:SetScript("OnUpdate", function(_, elapsed)
        left = left - elapsed

        if left < 0 then
            self:SetScript("OnUpdate", nil)

            for _, model in ipairs(models) do
                model:SetUnit("player")
            end
        end
    end)
end)
