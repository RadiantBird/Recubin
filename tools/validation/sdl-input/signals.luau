local status = workspace:FindChild("InputValidationStatus")
local screen = workspace:FindChild("ScreenInputButton")
local surfaceTarget = workspace:FindChild("SurfaceInputTarget")
local surface = surfaceTarget and surfaceTarget:FindChild("SurfaceInputGui")
local surfaceButton = surface and surface:FindChild("SurfaceInputButton")
local promptTarget = workspace:FindChild("ProximityInputTarget")
local prompt = promptTarget and promptTarget:FindChild("ProximityInputPrompt")
local passed = { screen = false, surface = false, prompt = false }

local function setStatus(text)
    if status then
        status.Text = text
    end
end

local function updateStatus()
    if passed.screen and passed.surface and passed.prompt then
        setStatus("PASS: ScreenGui, SurfaceGui and ProximityPrompt input")
    end
end

if screen then
    screen.Activated:Connect(function()
        print("SDL_INPUT ScreenGui.Activated")
        passed.screen = true
        if surfaceButton then
            surfaceButton.Text = "SURFACE GUI\n鶯と虹"
            print("SDL_INPUT SurfaceGui Japanese text updated")
        end
        setStatus("PASS: ScreenGui click (SDL mouse)\nNow click the orange SurfaceGui button.")
        updateStatus()
    end)
else
    print("SDL_INPUT ERROR: ScreenInputButton is missing")
end

if surfaceButton then
    surfaceButton.Activated:Connect(function()
        print("SDL_INPUT SurfaceGui.Activated")
        passed.surface = true
        setStatus("PASS: SurfaceGui click (SDL mouse)\nMove to the green cube and press E.")
        updateStatus()
    end)
else
    print("SDL_INPUT ERROR: SurfaceInputButton is missing")
end

if prompt then
    prompt.Triggered:Connect(function()
        print("SDL_INPUT ProximityPrompt.Triggered")
        passed.prompt = true
        setStatus("PASS: ProximityPrompt E (SDL keyboard)\nScreen, surface, and prompt input passed.")
        updateStatus()
    end)
else
    print("SDL_INPUT ERROR: ProximityInputPrompt is missing")
end

print("SDL_INPUT fixture ready: ScreenGui, SurfaceGui, ProximityPrompt")
