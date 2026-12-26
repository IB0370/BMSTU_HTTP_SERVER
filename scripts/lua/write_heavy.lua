-- сценарий C (write-heavy): 50% POST, 30% PUT/PATCH, 20% DELETE
-- id для PUT/PATCH/DELETE берём из недавних ответов сервера (response() ниже):
-- так после DELETE остаётся меньше «битых» id и сценарий действительно пишет,
-- а не проверяет одни 404. Пока known пуст (старт), берём случайный id 1..1000
-- из наполнения scripts/seed.sh.
math.randomseed(os.time())
local max_id = 1000

local known = {}
local known_count = 0
local known_pos = 1
local KNOWN_MAX = 300

function response(status, headers, body)
    local id = body and body:match('"id"%s*:%s*(%d+)')
    if id then
        known[known_pos] = tonumber(id)
        known_pos = known_pos % KNOWN_MAX + 1
        if known_count < KNOWN_MAX then
            known_count = known_count + 1
        end
    end
end

request = function()
    local r = math.random()
    local id = math.random(1, max_id)
    if known_count > 0 then
        local pick = known[math.random(1, known_count)]
        if pick then
            id = pick
        end
    end
    local json = {["Content-Type"] = "application/json"}
    if r < 0.5 then
        return wrk.format("POST", "/items", json,
            string.format('{"name":"item-%d","value":%d}', id, id))
    elseif r < 0.65 then
        return wrk.format("PUT", "/items/" .. id, json,
            string.format('{"name":"item-%d","value":%d}', id, id))
    elseif r < 0.8 then
        return wrk.format("PATCH", "/items/" .. id, json, '{"value":1}')
    else
        return wrk.format("DELETE", "/items/" .. id)
    end
end
