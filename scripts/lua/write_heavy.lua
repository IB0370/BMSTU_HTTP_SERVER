-- сценарий C (write-heavy): 50% POST, 30% PUT/PATCH, 20% DELETE
math.randomseed(os.time())
local max_id = 1000

request = function()
    local r = math.random()
    local id = math.random(1, max_id)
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
