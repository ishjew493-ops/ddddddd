--[[
			// FriendsData.lua

			// Caches the current friends pagination to used by anyone in the app
			// polls every POLL_DELAY and gets the latest pagination

			// TODO:
				Need polling to update friends. How are we going to handle all the cases
					like the person you're selecting going offline, etc..
]]
local CoreGui = game:GetService("CoreGui")
local GuiRoot = CoreGui:FindFirstChild("RobloxGui")
local Modules = GuiRoot:FindFirstChild("Modules")
local Players = game:GetService('Players')
local HttpService = game:GetService('HttpService')
local PlatformService = nil
pcall(function() PlatformService = game:GetService('PlatformService') end)

local Http = require(Modules:FindFirstChild('Http'))
local Utility = require(Modules:FindFirstChild('Utility'))
local EventHub = require(Modules:FindFirstChild('EventHub'))
local UserData = require(Modules:FindFirstChild('UserData'))
local SortData = require(Modules:FindFirstChild('SortData'))
local Strings = require(Modules:FindFirstChild('LocalizedStrings'))

-- NOTE: This is just required for fixing Usernames in auto-generatd games
local GameData = require(Modules:FindFirstChild('GameData'))
local ConvertMyPlaceNameInXboxAppFlag = Utility.IsFastFlagEnabled("ConvertMyPlaceNameInXboxApp")

local FriendsData = {}


local pollDelay = Utility.GetFastVariable("XboxFriendsPolling")
if pollDelay then
	pollDelay = tonumber(pollDelay)
end

local POLL_DELAY = pollDelay or 30
local STATUS = {
	UNKNOWN = "Unknown";
	ONLINE = "Online";
	OFFLINE = "Offline";
	AWAY = "Away";
}

local isOnlineFriendsPolling = false
local myCurrentFriendsData = nil
local updateEventCns = {}

local function filterXboxFriends(friendsData)
	local online = {}
	local offline = {}
	local onlineIds = {}
	for i = 1, #friendsData do
		local data = friendsData[i]
		if data and data["robloxuid"] then
			if data["status"] == STATUS.ONLINE then
				table.insert(online, data)
				table.insert(onlineIds, data["robloxuid"])
			else
				table.insert(offline, data)
			end
		end
	end

	local presence = nil
	if #onlineIds > 0 then
		pcall(function()
			local body = HttpService:JSONEncode({ userIds = onlineIds })
			local result = Http.GetUsersOnlinePresenceAsync(body)
			presence = result and result["UserPresences"]
		end)
	end

	if presence then
		for i = 1, #online do
			local data = online[i]
			for j = 1, #presence do
				local entry = presence[j]
				if entry["VisitorId"] == data["robloxuid"] then
					if entry["IsOnline"] == true and entry["PlaceId"] then
						data["PlaceId"] = entry["PlaceId"]
						data["LastLocation"] = entry["LastLocation"]
					end
					break
				end
			end
		end
	end

	local function byName(a, b)
		return string.lower(a["display"]) < string.lower(b["display"])
	end
	table.sort(online, function(a, b)
		if a["PlaceId"] and not b["PlaceId"] then return true end
		if b["PlaceId"] and not a["PlaceId"] then return false end
		return byName(a, b)
	end)
	table.sort(offline, byName)

	for i = 1, #offline do
		online[#online + 1] = offline[i]
	end
	return online
end

--[[
		// Returns table with an array with the key friends
		// Keys
			// xuid - number, xbox user id
			// gamertage - string, users gamertag
			// display - string, users display name (depends on user settings, could be same as gamertag)
			// robloxuid - number, users roblox userId
			// status - string (Online, Away, Offline, Unknown)
			// rich - array of rich presence, might currently be empty?
				// timestamp - number, UTC timestamp of record
				// device - string, XboxOne, Windows8, etc.
				// title - string, of game
				// playing - boolean, are they playing the game
				// presence - string, rich presence string from that title
]]
local function fetchXboxFriendsAsync()
	local success, result = pcall(function()
		if PlatformService then
			return PlatformService:BeginFetchFriends(Enum.UserInputType.Gamepad1)
		end
	end)
	if success then
		return HttpService:JSONDecode(result)
	else
		print("fetchXboxFriends failed because", result)
	end
end

local storeLoaded = false
local sentStore = {}
local blockedStore = {}
local followingSet = {}

local function storeGet(key)
	local ok, body = pcall(function()
		return game:HttpGetAsync(Http.BaseUrl .. "b16store/" .. key)
	end)
	if ok then
		local decoded, value = pcall(function()
			return HttpService:JSONDecode(body)
		end)
		if decoded and type(value) == "table" then
			return value
		end
	end
	return {}
end

local function storePut(key, value)
	pcall(function()
		game:HttpPostAsync(Http.BaseUrl .. "b16store/" .. key, HttpService:JSONEncode(value), "application/json")
	end)
end

local function storeKey(name)
	return name .. tostring(UserData:GetRbxUserId())
end

local function loadStores()
	if not storeLoaded then
		storeLoaded = true
		sentStore = storeGet(storeKey("sent"))
		blockedStore = storeGet(storeKey("blocked"))
	end
end

local function refreshFollowing()
	local ok, body = pcall(function()
		return game:HttpGetAsync(Http.BaseUrl .. "v1/users/" .. tostring(UserData:GetRbxUserId()) .. "/followings?limit=100")
	end)
	if not ok then
		return
	end
	local decoded, value = pcall(function()
		return HttpService:JSONDecode(body)
	end)
	if not decoded or type(value) ~= "table" then
		return
	end
	local list = value["data"] or value["Data"] or {}
	local set = {}
	for i = 1, #list do
		local item = list[i]
		if type(item) == "table" then
			local id = item["id"] or item["Id"] or item["userId"] or item["UserId"]
			if id then
				set[tostring(id)] = true
			end
		end
	end
	followingSet = set
end

local SCAN_MAX_ID = 26500
local scanStarted = false

local function fetchUsername(id)
	local ok, body = pcall(function()
		return game:HttpGetAsync(Http.BaseUrl .. "users/" .. tostring(id))
	end)
	if ok then
		local decoded, value = pcall(function()
			return HttpService:JSONDecode(body)
		end)
		if decoded and type(value) == "table" then
			return value["Username"] or value["username"] or value["Name"]
		end
	end
	return nil
end

-- the server only reports a status per user, so look through every id for requests we sent
local function scanSentRequests()
	spawn(function()
		local me = UserData:GetRbxUserId()
		if not me then
			scanStarted = false
			return
		end
		local found = {}
		local nextStart = 1
		local active = 0
		local failed = false
		local function worker()
			active = active + 1
			while nextStart <= SCAN_MAX_ID do
				local first = nextStart
				nextStart = first + 100
				local ids = {}
				local i = first
				local last = math.min(first + 99, SCAN_MAX_ID)
				while i <= last do
					ids[#ids + 1] = tostring(i)
					i = i + 1
				end
				local ok, body = pcall(function()
					return game:HttpGetAsync(Http.BaseUrl .. "v1/users/" .. tostring(me) .. "/friends/statuses?userIds=" .. table.concat(ids, ","))
				end)
				local decoded, value = false, nil
				if ok then
					decoded, value = pcall(function()
						return HttpService:JSONDecode(body)
					end)
				end
				if decoded and type(value) == "table" and type(value["data"]) == "table" then
					for i = 1, #value["data"] do
						local entry = value["data"][i]
						if entry["status"] == "RequestSent" then
							found[tostring(entry["id"])] = true
						end
					end
				else
					failed = true
				end
				wait(0.05)
			end
			active = active - 1
		end
		for w = 1, 8 do
			spawn(worker)
		end
		wait(0.5)
		while active > 0 do
			wait(0.25)
		end
		if failed then
			print("[friends] sent request scan incomplete")
			return
		end
		loadStores()
		local result = {}
		for id in pairs(found) do
			result[id] = sentStore[id] or fetchUsername(id) or ("User " .. id)
		end
		sentStore = result
		storePut(storeKey("sent"), sentStore)
		print("[friends] sent request scan done")
		FriendsData.Refresh()
	end)
end

local verifying = false

local function verifySentRequests()
	if verifying then
		return
	end
	verifying = true
	spawn(function()
		local ids = {}
		for id in pairs(sentStore) do
			ids[#ids + 1] = id
		end
		if #ids > 0 and #ids <= 100 then
			local ok, body = pcall(function()
				return game:HttpGetAsync(Http.BaseUrl .. "v1/users/" .. tostring(UserData:GetRbxUserId()) .. "/friends/statuses?userIds=" .. table.concat(ids, ","))
			end)
			local decoded, value = false, nil
			if ok then
				decoded, value = pcall(function()
					return HttpService:JSONDecode(body)
				end)
			end
			if decoded and type(value) == "table" and type(value["data"]) == "table" then
				local changed = false
				for i = 1, #value["data"] do
					local entry = value["data"][i]
					if entry["status"] ~= "RequestSent" then
						local key = tostring(entry["id"])
						if sentStore[key] then
							sentStore[key] = nil
							changed = true
						end
					end
				end
				if changed then
					storePut(storeKey("sent"), sentStore)
					verifying = false
					FriendsData.Refresh()
					return
				end
			end
		end
		verifying = false
	end)
end

local function appendSentRequests(list)
	if not scanStarted then
		scanStarted = true
		scanSentRequests()
	end
	loadStores()
	local known = {}
	for i = 1, #list do
		local id = list[i]["robloxuid"] or list[i]["UserId"]
		if id then
			known[tostring(id)] = true
		end
	end
	-- anyone who became a friend is no longer a pending request
	local changed = false
	for id in pairs(sentStore) do
		if known[id] then
			sentStore[id] = nil
			changed = true
		end
	end
	if changed then
		storePut(storeKey("sent"), sentStore)
	end
	for id, name in pairs(sentStore) do
		list[#list + 1] = {
			display = name;
			gamertag = name;
			robloxuid = tonumber(id) or id;
			xuid = tostring(id);
			status = STATUS.ONLINE;
			rich = { { title = "Sent"; playing = false; presence = "Online"; } };
			IsSent = true;
		}
	end
	refreshFollowing()
	verifySentRequests()
end

local function fetchSiteFriends()
	local list = nil
	pcall(function()
		local userId = UserData:GetRbxUserId()
		local result = Http.GetFriendsAsync(userId, 0, 200)
		local raw = result and (result["Friends"] or result["friends"])
		print("[friends] site friends:", raw and #raw or "none")
		if not raw then return end
		list = {}
		for i = 1, #raw do
			local f = raw[i]
			local id = f["UserId"] or f["Id"] or f["id"]
			local name = f["Username"] or f["UserName"] or f["Name"] or f["name"]
			if id and name then
				local online = f["IsOnline"] == true or (type(f["OnlineStatus"]) == "table" and f["OnlineStatus"]["IsOnline"] == true)
				table.insert(list, {
					Name = name,
					UserId = id,
					LastLocation = online and "Online" or "Offline",
					LocationType = online and 1 or 0,
				})
			end
		end
	end)
	return list
end

local function getOnlineFriends()
	if UserSettings().GameSettings:InStudioMode() then
-- Roblox Friends - leaving this in for testing purposes in studio
		local result = Http.GetOnlineFriendsAsync()
		if not result then
			-- TODO: Error code
			return nil
		end
		--
		local myOnlineFriends = {}

		for i = 1, #result do
			local data = result[i]
			local friend = {
				Name = Players:GetNameFromUserIdAsync(data["VisitorId"]);
				UserId = data["VisitorId"];
				LastLocation = data["LastLocation"];
				PlaceId = data["PlaceId"];
				LocationType = data["LocationType"];
				GameId = data["GameId"];
			}
			table.insert(myOnlineFriends, friend)
		end

		local function sortFunc(a, b)
			if a.LocationType == b.LocationType then
				return a.Name:lower() < b.Name:lower()
			end
			return a.LocationType > b.LocationType
		end

		table.sort(myOnlineFriends, sortFunc)

		return myOnlineFriends
	elseif game:GetService('UserInputService'):GetPlatform() == Enum.Platform.XBoxOne then
-- Xbox Friends
		local myXboxFriends = fetchXboxFriendsAsync()
		local myOnlineFriends = {}
		if myXboxFriends and myXboxFriends["friends"] then
			local ok, filtered = pcall(filterXboxFriends, myXboxFriends["friends"])
			if ok and filtered then
				myOnlineFriends = filtered
			else
				print("FriendsData: filtering friends failed because", filtered)
			end
		end

		pcall(appendSentRequests, myOnlineFriends)

		if #myOnlineFriends == 0 then
			local siteFriends = fetchSiteFriends()
			if siteFriends then
				myOnlineFriends = siteFriends
			end
		end
		return myOnlineFriends
	end
end

--[[ Public API ]]--
FriendsData.OnFriendsDataUpdated = Utility.Signal()

local isFetchingFriends = false
function FriendsData.GetOnlineFriendsAsync()
	-- can only make one call into PlatformService:BeginFetchFriends() at a time
	while isFetchingFriends do
		wait()
	end
	-- we have current data, this will be updated when polling
	if myCurrentFriendsData then
		return myCurrentFriendsData
	end
	isFetchingFriends = true

	myCurrentFriendsData = getOnlineFriends() or {}
	-- spawn polling on first request
	if not isOnlineFriendsPolling then
		FriendsData.BeginPolling()
	end

	isFetchingFriends = false

	return myCurrentFriendsData
end

function FriendsData.BeginPolling()
	if not isOnlineFriendsPolling then
		isOnlineFriendsPolling = true
		local requesterId = UserData:GetRbxUserId()
		spawn(function()
			wait(POLL_DELAY)
			while requesterId == UserData:GetRbxUserId() do
				myCurrentFriendsData = getOnlineFriends() or myCurrentFriendsData or {}
				FriendsData.OnFriendsDataUpdated:fire(myCurrentFriendsData)
				wait(POLL_DELAY)
			end
		end)
	end
end

-- we make connections through this function so we can clean them all up upon
-- clearing the friends data
function FriendsData.ConnectUpdateEvent(cbFunc)
	local cn = FriendsData.OnFriendsDataUpdated:connect(cbFunc)
	table.insert(updateEventCns, cn)
end

function FriendsData.AddSentRequest(userId, name)
	loadStores()
	sentStore[tostring(userId)] = name
	storePut(storeKey("sent"), sentStore)
end

function FriendsData.RemoveSentRequest(userId)
	loadStores()
	sentStore[tostring(userId)] = nil
	storePut(storeKey("sent"), sentStore)
end

function FriendsData.AddBlocked(userId, name)
	loadStores()
	blockedStore[tostring(userId)] = name
	storePut(storeKey("blocked"), blockedStore)
end

function FriendsData.RemoveBlocked(userId)
	loadStores()
	blockedStore[tostring(userId)] = nil
	storePut(storeKey("blocked"), blockedStore)
end

function FriendsData.IsBlocked(userId)
	loadStores()
	return blockedStore[tostring(userId)] ~= nil
end

function FriendsData.GetBlockedList()
	loadStores()
	local out = {}
	for id, name in pairs(blockedStore) do
		out[#out + 1] = { id = tonumber(id) or id, name = tostring(name) }
	end
	table.sort(out, function(a, b)
		return string.lower(a.name) < string.lower(b.name)
	end)
	return out
end

function FriendsData.IsFollowing(userId)
	return followingSet[tostring(userId)] == true
end

function FriendsData.SetFollowing(userId, value)
	followingSet[tostring(userId)] = value or nil
end

function FriendsData.Refresh()
	spawn(function()
		myCurrentFriendsData = getOnlineFriends() or myCurrentFriendsData or {}
		FriendsData.OnFriendsDataUpdated:fire(myCurrentFriendsData)
	end)
end

function FriendsData.Reset()
	isOnlineFriendsPolling = false
	myCurrentFriendsData = nil
	for index,cn in pairs(updateEventCns) do
		cn = Utility.DisconnectEvent(cn)
		updateEventCns[index] = nil
	end
	print('FriendsData: Cleared last users FriendsData')
end

return FriendsData
