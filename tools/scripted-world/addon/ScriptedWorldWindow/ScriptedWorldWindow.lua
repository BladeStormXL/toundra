-- What the picture shows: the same window six times. From the left, above: as it is; one and a half times as large; larger and
-- turned. Below: with an animation that leaves it as it is, to be equal to the first; smaller and turned, cut by an upright frame
-- around it; and one that lies beside the screen and is moved onto it.
-- Each window holds, from the top: a border, a title with an icon in it, a turned icon in a child frame; a round icon, a sweep, a
-- cooldown, a picture with borders and repeats; a list that is cut, a status bar, a ScrollFrame with a text and a model.
-- The minimap is in the large one. Models, the minimap and what the ScrollFrame shows do not turn.
local FOLDER = "Interface\\AddOns\\ScriptedWorldWindow\\"
local ICON = "Interface\\Icons\\Spell_Fire_FlameBolt"
local OTHER = "Interface\\Icons\\INV_Misc_Gem_Sapphire_02"
local WHITE = "Interface\\Buttons\\WHITE8X8"
local SCALE, MOVE, TURN = 2, 3, 4
local REPEAT_BOTH, CLIP_ALL, NOTHING_SHOWS = 3, 3, 3
local WIDTH, HEIGHT = 240, 190
local answers = {}
local models = {}
local root, group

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

local function Text(parent, x, y, size, words)
    local text = parent:CreateFontString(nil, "OVERLAY")
    text:SetFont("Fonts\\FRIZQT__.TTF", size)
    text:SetPoint("TOPLEFT", parent, "TOPLEFT", x, -y)
    text:SetShadowColor(0, 0, 0, 1)
    text:SetShadowOffset(1, -1)
    text:SetText(words)
    return text
end

local function List(window)
    local list = Place(CreateFrame("Frame", nil, window), window, 12, 92, 100, 45)
    Ask("DrawingClip", list, CLIP_ALL)
    Texture(list, WHITE, -10, -10, 200, 100, "BACKGROUND"):SetVertexColor(0.25, 0.25, 0.4)

    for index = 0, 3 do
        local row = Place(CreateFrame("Frame", nil, list), list, 4, index * 16 - 8, 120, 14)
        Texture(row, index % 2 == 0 and ICON or OTHER, 0, 0, 14)
        Text(row, 18, 1, 11, "a row that is cut " .. index)
    end
end

local function Window(parent, x, y)
    local window = Place(CreateFrame("Frame", nil, parent), parent, x, y, WIDTH, HEIGHT)
    window:SetBackdrop({ bgFile = "Interface\\Tooltips\\UI-Tooltip-Background", edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
        tile = true, tileSize = 16, edgeSize = 16, insets = { left = 4, right = 4, top = 4, bottom = 4 } })
    window:SetBackdropColor(0.3, 0.2, 0.1, 1)
    Text(window, 12, 10, 14, "|cffffd100A window|r with |T" .. OTHER .. ":16|t in it")
    local child = Place(CreateFrame("Frame", nil, window), window, 200, 8, 28)
    Ask("DrawingTurn", Texture(child, ICON, 0, 0, 24), 0.125, 0.5, 0.5)

    local mask = Texture(window, FOLDER .. "Round", 12, 38, 44)
    Ask("DrawingMasks", Texture(window, ICON, 12, 38, 44), 1, mask, NOTHING_SHOWS, NOTHING_SHOWS)
    Ask("DrawingEffect", Texture(window, ICON, 64, 38, 44), 0, 0, 0, 0.7, 0, 0, 0, 0, 0)
    local cooled = Texture(window, OTHER, 116, 38, 44)
    local cooldown = CreateFrame("Cooldown", nil, window, "CooldownFrameTemplate")
    cooldown:SetAllPoints(cooled)
    cooldown:SetCooldown(GetTime() - 60, 200)
    Ask("DrawingPicture", Texture(window, FOLDER .. "Cells", 168, 38, 60, 44), REPEAT_BOTH, 0.25, 0.25, 0.75, 0.75, 4, 4, 4, 4, 1)
    List(window)

    local bar = Place(CreateFrame("StatusBar", nil, window), window, 12, 146, 100, 12)
    bar:SetStatusBarTexture("Interface\\TargetingFrame\\UI-StatusBar")
    bar:SetStatusBarColor(0.1, 0.8, 0.2)
    bar:SetMinMaxValues(0, 100)
    bar:SetValue(65)
    Text(bar, 34, 0, 10, "65 / 100")
    Text(window, 12, 164, 10, "small letters, 0123456789")

    local scroll = Place(CreateFrame("ScrollFrame", nil, window), window, 120, 92, 50, 45)
    local held = CreateFrame("Frame", nil, scroll)
    held:SetWidth(100)
    held:SetHeight(100)
    scroll:SetScrollChild(held)
    Texture(held, WHITE, 0, 0, 100, 100, "BACKGROUND"):SetVertexColor(0.4, 0.2, 0.3)
    Texture(held, ICON, 30, 20, 40)
    Text(held, 2, 4, 11, "scrolled text")

    models[#models + 1] = Place(CreateFrame("PlayerModel", nil, window), window, 176, 88, 54, 92)
    return window
end

local function Animate(window, property, across, down)
    local animation = group:CreateAnimation("Animation")
    animation:SetDuration(1000)
    animation:SetOrder(1)
    Ask("DrawingAnimation", animation, property, window, 0, 0.5, 0.5, 0, 0, 0, across, down, 0, 0, across, down, 0, 0)
end

root = CreateFrame("Frame", "ScriptedWorldWindow", UIParent)
root:SetAllPoints(UIParent)
root:SetFrameStrata("DIALOG")
root:RegisterEvent("PLAYER_ENTERING_WORLD")
root:SetScript("OnEvent", function(self)
    self:UnregisterEvent("PLAYER_ENTERING_WORLD")
    Texture(self, WHITE, 0, 0, 1024, 600, "BACKGROUND"):SetVertexColor(0.1, 0.1, 0.16)
    group = CreateFrame("Frame", nil, UIParent):CreateAnimationGroup()
    Window(self, 10, 10)

    local large = Window(self, 330, 58)
    Animate(large, SCALE, 1.5, 1.5)
    local turned = Window(self, 720, 80)
    Animate(turned, SCALE, 1.2, 1.2)
    Animate(turned, TURN, 0.0625, 0)

    local same = Window(self, 10, 300)
    Animate(same, SCALE, 1, 1)
    Animate(same, TURN, 0, 0)

    local cut = Place(CreateFrame("Frame", nil, self), self, 330, 330, 200, 150)
    Texture(cut, WHITE, 0, 0, 200, 150, "BACKGROUND"):SetVertexColor(0.2, 0.25, 0.2)
    Ask("DrawingClip", cut, CLIP_ALL)
    local small = Window(cut, 10, 10)
    Animate(small, SCALE, 0.9, 0.9)
    Animate(small, TURN, -0.05, 0)

    local moved = Window(self, -900, 300)
    Animate(moved, MOVE, 1500, 20)

    Minimap:SetParent(large)
    Minimap:ClearAllPoints()
    Minimap:SetPoint("BOTTOMRIGHT", large, "TOPRIGHT", -45, -92)
    Minimap:SetWidth(40)
    Minimap:SetHeight(40)
    group:Play()

    local state = Text(self, 20, 540, 12, "")
    local waited = 0
    self:SetScript("OnUpdate", function(_, elapsed)
        waited = waited + elapsed

        -- The character is there some time after the world.
        if waited > 10 then
            waited = -1000

            for _, model in ipairs(models) do
                model:SetUnit("player")
            end
        end

        state:SetText("answers " .. table.concat(answers, ""))
    end)
end)
