-- Third-person camera, on the Player Body object. Blocks have no camera
-- blocks, so this one is Lua only.
--
-- psxsplash walks the player (its position is the player's eyes) and, by
-- default, puts the camera there: first person. This script takes the camera
-- over. The right stick, or L1 and R1, turn it around the player, the player
-- walks by the way it looks, and this body stands where the player is and turns
-- to the way it walks.
--
-- Positions are in GTE units: one metre is 1/100 at the scene's GTE scaling
-- of 100. Y points down while the game runs, so up is -y. For angles, 1 is
-- 180 degrees.

local DISTANCE = FixedPoint.new(3) / 100   -- 3 m behind the player
local HEIGHT = FixedPoint.new(1) / 100     -- 1 m above the player's eyes
local EYES = FixedPoint.new(18) / 1000     -- the Player's height, 1.8 m: eyes to feet
local TURN = FixedPoint.new(2) / 100       -- 3.6 degrees a frame at full stick

local yaw       -- the way the camera looks
local facing    -- the way the body faces

function onCreate(self)
    Camera.FollowPsxPlayer(false)
    -- The camera turns in the player's place.
    Player.SetAction(PlayerAction.TurnLeft, nil)
    Player.SetAction(PlayerAction.TurnRight, nil)
    Player.SetAction(PlayerAction.LookUp, nil)
    Player.SetAction(PlayerAction.LookDown, nil)
    yaw = Player.GetRotation().y
    facing = yaw
end

function onUpdate(self, dt)
    local turn = Input.GetAnalog(1, 1)
    yaw = yaw + turn * TURN * dt / 4096
    Player.SetMoveYaw(yaw)

    local way = Player.GetMoveDirection()  -- nil while it stands
    if way then
        -- A quarter of what is left each frame, the short way round.
        local left = way - facing
        if left > FixedPoint.new(1) then left = left - 2 end
        if left < FixedPoint.new(-1) then left = left + 2 end
        facing = way - left + left / 4
    end

    local eyes = Player.GetPosition()
    -- The body's origin is at its feet.
    Entity.SetPosition(self, Vec3.new(eyes.x, eyes.y + EYES, eyes.z))
    Entity.SetRotationY(self, facing)
    -- Look along the yaw, then step back along that direction.
    Camera.SetRotation(Vec3.new(0, yaw, 0))
    local forward = Camera.GetForward()
    Camera.SetPosition(Vec3.new(eyes.x - forward.x * DISTANCE, eyes.y - HEIGHT, eyes.z - forward.z * DISTANCE))
    Camera.LookAt(eyes)
end
