-- What the picture shows, from the top, each row from the left. All goes there and back for ever, and the line at the bottom
-- says how far it is; the first of a row is the piece without an animation.
-- 1. a sheet of four cells; the same on a turned texture; coordinates that move without a repeat, to the right, then down;
--    with a repeat; in a tiled file; with borders that stay;
-- 2. a sweep; a sweep with a soft end; a mask that moves; one that grows; one that turns;
-- 3. alpha, scale from the middle and from a corner, move, turn, colour, a colour that adds, two animations on one texture;
-- 4. a texture of another frame, cut by that frame; a frame with all it holds that fades; a text that moves, one in colours;
--    one whose group ended and keeps its alpha, and the same without that.
local FOLDER = "Interface\\AddOns\\ScriptedWorldAnimations\\"
local ICON = "Interface\\Icons\\Spell_Fire_FlameBolt"
local OTHER = "Interface\\Icons\\INV_Misc_Gem_Sapphire_02"
local ALPHA, SCALE, MOVE, TURN, COORDINATES, FRAMES, ANGLES, COLOUR = 1, 2, 3, 4, 5, 6, 7, 8
local ADD, REPEAT_X, KEEP_ALPHA, NOTHING_SHOWS = 1, 1, 1, 3
local TIME = 24
local answers = {}
local root, group, first

local function Ask(name, ...)
    answers[#answers + 1] = _G[name] and _G[name](...) or "-"
end

local function Texture(parent, file, x, y, width, height)
    local texture = parent:CreateTexture(nil, "ARTWORK")
    texture:SetTexture(file)
    texture:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    texture:SetWidth(width)
    texture:SetHeight(height or width)
    return texture
end

local function Cells(x, y, width, height)
    local texture = Texture(root, FOLDER .. "Cells", x, y, width, height)
    texture:SetTexCoord(0.25, 0.75, 0.25, 0.75)
    return texture
end

local function Animate(target, property, from, to, more)
    more = more or {}
    local animation = (more.group or group):CreateAnimation("Animation")
    animation:SetDuration(more.time or TIME)
    animation:SetOrder(1)
    Ask("DrawingAnimation", animation, property, target, more.flags or 0, more.x or 0.5, more.y or 0.5, more.columns or 0, more.rows or 0,
        more.frames or 0, from[1] or 0, from[2] or 0, from[3] or 0, from[4] or 0, to[1] or 0, to[2] or 0, to[3] or 0, to[4] or 0)
    first = first or animation
    return target
end

local function Frame(x, y, width, height)
    local frame = CreateFrame("Frame", nil, root)
    frame:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    frame:SetWidth(width)
    frame:SetHeight(height)
    return frame
end

local function Text(x, y, words)
    local text = root:CreateFontString(nil, "ARTWORK")
    text:SetFont("Fonts\\FRIZQT__.TTF", 14)
    text:SetPoint("TOPLEFT", root, "TOPLEFT", x, -y)
    text:SetText(words)
    return text
end

local function SheetRow(y)
    local sheet = { columns = 2, rows = 2, frames = 4 }
    Cells(20, y, 80)
    Animate(Cells(120, y, 80), FRAMES, {}, {}, sheet)
    local turned = Animate(Cells(230, y + 10, 60), FRAMES, {}, {}, sheet)
    Ask("DrawingTurn", turned, 0.125, 0.5, 0.5)
    Animate(Cells(320, y, 80), COORDINATES, { 0, 0 }, { 1, 0 })
    Animate(Cells(420, y, 80), COORDINATES, { 0, 0 }, { 0, 1 })

    local repeated = Texture(root, FOLDER .. "Cells", 520, y, 160, 80)
    Ask("DrawingPicture", repeated, REPEAT_X, 0.25, 0.25, 0.75, 0.75, 0, 0, 0, 0, 2.5)
    Animate(repeated, COORDINATES, { 0, 0 }, { 1, 0 })

    local tiled = root:CreateTexture(nil, "ARTWORK")
    tiled:SetTexture(FOLDER .. "Round", true)
    tiled:SetPoint("TOPLEFT", root, "TOPLEFT", 700, -y)
    tiled:SetWidth(120)
    tiled:SetHeight(80)
    tiled:SetTexCoord(0, 3, 0, 2)
    Animate(tiled, COORDINATES, { 0, 0 }, { 0.5, 0.5 })

    local bordered = Texture(root, FOLDER .. "Cells", 840, y, 120, 80)
    Ask("DrawingPicture", bordered, 0, 0.25, 0.25, 0.75, 0.75, 4, 4, 4, 4, 2)
    Animate(bordered, COORDINATES, { 0, 0 }, { 0.5, 0 })
end

local function MaskOf(x, y)
    local mask = Texture(root, FOLDER .. "Round", x, y, 80)
    Ask("DrawingMasks", Texture(root, ICON, x, y, 80), 1, mask, NOTHING_SHOWS, NOTHING_SHOWS)
    return mask
end

local function MaskRow(y)
    Texture(root, ICON, 20, y, 80)
    Animate(Texture(root, ICON, 120, y, 80), ANGLES, { 0, 0 }, { 0, 1 })
    local soft = Texture(root, ICON, 220, y, 80)
    Ask("DrawingEffect", soft, 0, 0, 0, 1, 0.1, 0, 0, 0, 0)
    Animate(soft, ANGLES, { 0, 0.3 }, { 1, 1.3 })
    MaskOf(320, y)
    Animate(MaskOf(420, y), MOVE, { -40, 0 }, { 40, 0 })
    Animate(MaskOf(520, y), SCALE, { 0.2, 0.2 }, { 1, 1 })
    local turned = Animate(MaskOf(620, y), TURN, { 0 }, { 0.5 })
    turned:SetHeight(40)
end

local function PlaceRow(y)
    Texture(root, ICON, 20, y, 64)
    Animate(Texture(root, ICON, 120, y, 64), ALPHA, { 0 }, { 1 })
    Animate(Texture(root, ICON, 220, y, 64), SCALE, { 0.25, 0.25 }, { 1, 1 })
    Animate(Texture(root, ICON, 320, y, 64), SCALE, { 0.25, 0.25 }, { 1, 1 }, { x = 0, y = 0 })
    Animate(Texture(root, ICON, 420, y, 64), MOVE, { 0, -20 }, { 0, 20 })
    Animate(Texture(root, ICON, 520, y, 64), TURN, { 0 }, { 1 })
    Animate(Texture(root, OTHER, 620, y, 64), COLOUR, { 1, 0, 0, 1 }, { 1, 1, 1, 1 })
    local added = Texture(root, OTHER, 720, y, 64)
    added:SetVertexColor(1, 0.5, 0, 1)
    Animate(added, COLOUR, { 0, 0, 0, 0 }, { -1, 0.5, 0, 0 }, { flags = ADD })
    local both = Texture(root, ICON, 820, y, 64)
    Animate(both, TURN, { 0 }, { 0.5 })
    Animate(both, MOVE, { 0, 0 }, { 60, 0 })
end

local function OtherRow(y)
    local cut = Frame(20, y, 120, 64)
    Ask("DrawingClip", cut, 3)
    local ground = Texture(cut, "Interface\\Buttons\\WHITE8X8", 20, y, 120, 64)
    ground:SetVertexColor(0.3, 0.3, 0.4)
    ground:SetDrawLayer("BACKGROUND")
    Animate(Texture(cut, ICON, 20, y, 64), MOVE, { -60, 0 }, { 120, 0 })

    local faded = Frame(160, y, 150, 64)
    Texture(faded, ICON, 160, y, 64)
    local below = CreateFrame("Frame", nil, faded)
    Texture(below, OTHER, 240, y, 64)
    Animate(faded, ALPHA, { 0.1 }, { 1 })

    Text(330, y, "a text that stays")
    Animate(Text(330, y + 20, "a text that moves"), MOVE, { 0, 0 }, { 80, -20 })
    Animate(Text(540, y, "a text in colours"), COLOUR, { 1, 0, 0, 1 }, { 0, 1, 0, 1 })

    for index = 1, 2 do
        local own = root:CreateAnimationGroup()
        Animate(Texture(root, ICON, 720 + index * 80, y, 64), ALPHA, { 1 }, { 0.25 }, { group = own, time = 1 })
        Ask("DrawingGroupEnd", own, index == 1 and KEEP_ALPHA or 0)
        own:Play()
    end
end

root = CreateFrame("Frame", "ScriptedWorldAnimations", UIParent)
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
    group = CreateFrame("Frame", nil, UIParent):CreateAnimationGroup()
    group:SetLooping("BOUNCE")
    SheetRow(30)
    MaskRow(140)
    PlaceRow(250)
    OtherRow(350)
    group:Play()

    local state = Text(20, 450, "")
    self:SetScript("OnUpdate", function()
        state:SetText(string.format("%.3f of the way, answers %s", first:GetProgress(), table.concat(answers, "")))
    end)
end)
