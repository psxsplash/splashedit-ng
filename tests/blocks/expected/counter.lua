local score = 0
local speed = 0.5
local label = "Score: "
local done = false

function onCreate(self)
    for i = 1, 3 do
        score = score + 1
        for j = 1, 2 do
            speed = speed - 0.25
        end
    end
    if score > (score + 2) * 3 % 4 then
        speed = score - (1 - 0.1)
    else
        done = not (score == -3)
    end
    Debug.Log(label .. score .. "!")

    label = "Count \"x\"\n"
end

function onUpdate(self, dt)
    while not (done or score > 100) do
        score = score + speed / 1.25
    end
    while score < 0 and not done do
        score = Random.Range(1, 10)
    end
end
