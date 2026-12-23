--[[
			// FriendsView.lua

			// Creates a view for the users friends.
			// Handles user input, updating view

			TODO:
				Connect selected/deselected to change color
]]
local CoreGui = Game:GetService("CoreGui")
local GuiRoot = CoreGui:FindFirstChild("RobloxGui")
local Modules = GuiRoot:FindFirstChild("Modules")
local PlatformService = nil
pcall(function() PlatformService = game:GetService('PlatformService') end)
local UserInputService = game:GetService('UserInputService')
local GuiService = game:GetService('GuiService')

local FriendsData = require(Modules:FindFirstChild('FriendsData'))
local FriendPresenceItem = require(Modules:FindFirstChild('FriendPresenceItem'))
local SideBarModule = require(Modules:FindFirstChild('SideBar'))
local Strings = require(Modules:FindFirstChild('LocalizedStrings'))
local Utility = require(Modules:FindFirstChild('Utility'))
local GameJoinModule = require(Modules:FindFirstChild('GameJoin'))
local Errors = require(Modules:FindFirstChild('Errors'))
local ErrorOverlayModule = require(Modules:FindFirstChild('ErrorOverlay'))
local EventHub = require(Modules:FindFirstChild('EventHub'))
local ScreenManager = require(Modules:FindFirstChild('ScreenManager'))
local HttpService = game:GetService('HttpService')
local Http = require(Modules:FindFirstChild('Http'))
local BaseOverlay = require(Modules:FindFirstChild('BaseOverlay'))
local TextBoxModule = require(Modules:FindFirstChild('TextBox'))
local GlobalSettings = require(Modules:FindFirstChild('GlobalSettings'))
local SoundManager = require(Modules:FindFirstChild('SoundManager'))

-- Array of tables
	-- see FriendsData - fetchXboxFriends() for full documentation
local myFriendsData = nil

local FOLLOW_MODE = 2

local SIDE_BAR_ITEMS = {
	JoinGame =  string.upper(Strings:LocalizedString("JoinGameWord"));
	ViewDetails = string.upper(Strings:LocalizedString("ViewGameDetailsWord"));
	ViewProfile = string.upper(Strings:LocalizedString("ViewGamerCardWord"));
}

-- side bar is shared between all views
local SideBar = SideBarModule()

local function setPresenceData(item, data)
	if UserSettings().GameSettings:InStudioMode() then
		item:SetAvatarImage(data.UserId)
		item:SetNameText(data.Name)
		item:SetPresence(data.LastLocation, data.PlaceId ~= nil)
	elseif UserInputService:GetPlatform() == Enum.Platform.XBoxOne then
		local rbxuid = data["robloxuid"]
		item:SetAvatarImage(rbxuid)
		item:SetNameText(data["display"])
		if data["IsSent"] then
			item:SetPresence("Sent", false)
		elseif data["rich"] and data["rich"][#data["rich"]] and data["rich"][#data["rich"]]["title"] == "Friend request" then
			item:SetPresence("Receiving", false)
		elseif data["PlaceId"] and data["LastLocation"] then
			item:SetPresence(data["LastLocation"], true)
		else
			local richTbl = data["rich"]
			local presence = richTbl and richTbl[#richTbl]
			item:SetPresence(presence and presence["title"] or data["status"] or "Offline", false)
		end
	end
end

local SEARCH_ENTRY_ID = "2000000001"
local REQUESTS_HEADER_ID = "2000000002"

local function entryId(data)
	return tostring(data["xuid"] or "")
end

local function isSearchEntry(data)
	return entryId(data) == SEARCH_ENTRY_ID
end

local function isHeaderEntry(data)
	return entryId(data) == REQUESTS_HEADER_ID
end

local function isIncomingEntry(data)
	local rich = data["rich"]
	local last = rich and rich[#rich]
	return last ~= nil and last["title"] == "Friend request"
end

local function isSentEntry(data)
	return data["IsSent"] == true
end

local function isRequestEntry(data)
	return isIncomingEntry(data) or isSentEntry(data)
end

local function isOnlineEntry(data)
	if data["status"] == "Offline" then return false end
	local rich = data["rich"]
	local last = rich and rich[#rich]
	if last and last["title"] == "Offline" then return false end
	return true
end

local function userIdOf(data)
	return data["robloxuid"] or data["UserId"]
end

--[[ Web calls ]]--
local function apiGet(path)
	local ok, result = pcall(function()
		return game:HttpGetAsync(Http.BaseUrl .. path)
	end)
	if not ok then
		print("[friends] get failed", path, result)
		return nil
	end
	local decoded, value = pcall(function()
		return HttpService:JSONDecode(result)
	end)
	if decoded then
		return value
	end
	return nil
end

local function apiPost(path, body, contentType)
	local ok, result = pcall(function()
		return game:HttpPostAsync(Http.BaseUrl .. path, body or "{}", contentType or "application/json")
	end)
	if not ok then
		print("[friends] post failed", path, result)
		return false, nil
	end
	return true, result
end

local function apiDelete(path)
	return apiPost(path .. "?b16method=DELETE", "{}", "application/json")
end

local function showMessage(title, message)
	ScreenManager:OpenScreen(ErrorOverlayModule({ Title = title, Msg = message }, true), false)
end

local function lookupUsers(name)
	local encoded = HttpService:UrlEncode(name)
	local paths = {
		"v1/users/search?limit=10&keyword=" .. encoded,
		"users/get-by-username?username=" .. encoded,
	}
	local lowered = string.lower(name)
	for i = 1, #paths do
		local result = apiGet(paths[i])
		if type(result) == "table" then
			local list = result["data"] or result["Data"] or result["users"] or result["Users"] or result
			if type(list) == "table" then
				if list["Id"] or list["id"] then
					list = { list }
				end
				local exact = {}
				local similar = {}
				for j = 1, #list do
					local entry = list[j]
					if type(entry) == "table" then
						local entryName = entry["name"] or entry["Name"] or entry["username"] or entry["Username"] or entry["UserName"]
						local entryIdValue = entry["id"] or entry["Id"] or entry["userId"] or entry["UserId"]
						if entryName and entryIdValue then
							local item = { id = entryIdValue, name = tostring(entryName) }
							if string.lower(item.name) == lowered then
								exact[#exact + 1] = item
							else
								similar[#similar + 1] = item
							end
						end
					end
				end
				for j = 1, #similar do
					exact[#exact + 1] = similar[j]
				end
				if #exact > 0 then
					return exact
				end
			end
		end
	end
	return {}
end

local function sendRequestTo(user)
	local sent = apiPost("v1/friends/" .. tostring(user.id) .. "/request")
	if not sent then
		sent = apiPost("v1/users/" .. tostring(user.id) .. "/request-friendship")
	end
	if sent then
		FriendsData.AddSentRequest(user.id, user.name)
		FriendsData.Refresh()
		showMessage("ADD FRIEND", "Friend request sent to " .. user.name .. ".")
	else
		showMessage("ADD FRIEND", "The friend request could not be sent.")
	end
end


local function refreshAfter(path)
	spawn(function()
		apiPost(path)
		FriendsData.Refresh()
	end)
end

local function doFollow(userId, name, follow)
	local path = "v1/users/" .. tostring(userId) .. (follow and "/follow" or "/unfollow")
	if apiPost(path) then
		FriendsData.SetFollowing(userId, follow)
		showMessage("FRIENDS", (follow and "You are now following " or "You unfollowed ") .. name .. ".")
	else
		showMessage("FRIENDS", "Could not " .. (follow and "follow " or "unfollow ") .. name .. ".")
	end
end

local function doBlock(userId, name, block)
	local path = (block and "userblock/blockuser" or "userblock/unblockuser") .. "?userId=" .. tostring(userId)
	local ok, result = apiPost(path, "userId=" .. tostring(userId), "application/x-www-form-urlencoded")
	if ok and type(result) == "string" and string.find(result, '"success"%s*:%s*false') then
		ok = false
	end
	if ok then
		if block then
			FriendsData.AddBlocked(userId, name)
		else
			FriendsData.RemoveBlocked(userId)
		end
		showMessage("BLOCKLIST", name .. (block and " is blocked." or " is unblocked."))
	else
		showMessage("BLOCKLIST", "Could not " .. (block and "block " or "unblock ") .. name .. ".")
	end
end

_G.B16Unblock = function(userId, name)
	doBlock(userId, name, false)
end

local function addSocialItems(userId, name)
	if FriendsData.IsFollowing(userId) then
		SideBar:AddItem("UNFOLLOW", function()
			spawn(function() doFollow(userId, name, false) end)
		end)
	else
		SideBar:AddItem("FOLLOW", function()
			spawn(function() doFollow(userId, name, true) end)
		end)
	end
	if FriendsData.IsBlocked(userId) then
		SideBar:AddItem("UNBLOCK", function()
			spawn(function() doBlock(userId, name, false) end)
		end)
	else
		SideBar:AddItem("BLOCK", function()
			spawn(function() doBlock(userId, name, true) end)
		end)
	end
end

local function openUserOptions(user)
	spawn(function()
		wait(0.3)
		SideBar:RemoveAllItems()
		SideBar:AddItem("ADD FRIEND", function()
			spawn(function()
				sendRequestTo(user)
			end)
		end)
		addSocialItems(user.id, user.name)
		ScreenManager:OpenScreen(SideBar, false)
	end)
end

--[[ Overlays ]]--
local function createAddFriendOverlay()
	local this = BaseOverlay()
	local typedName = ""

	local icon = Utility.Create'ImageLabel'
	{
		Name = "IconImage";
		Size = UDim2.new(0, 296, 0, 259);
		BackgroundTransparency = 1;
		Image = 'rbxasset://textures/ui/Shell/Icons/FriendsIcon@1080.png';
		ZIndex = this.BaseZIndex;
	}
	this:SetImage(icon)

	Utility.Create'TextLabel'
	{
		Name = "TitleText";
		Size = UDim2.new(0, 0, 0, 0);
		Position = UDim2.new(0, this.RightAlign, 0, 136);
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.HeaderSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = "ADD FRIEND";
		TextXAlignment = Enum.TextXAlignment.Left;
		ZIndex = this.BaseZIndex;
		Parent = this.Container;
	}
	Utility.Create'TextLabel'
	{
		Name = "HintText";
		Size = UDim2.new(0, 762, 0, 40);
		Position = UDim2.new(0, this.RightAlign, 0, 210);
		BackgroundTransparency = 1;
		Font = GlobalSettings.LightFont;
		FontSize = GlobalSettings.TitleSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = "Enter the username of the player you want to add.";
		TextXAlignment = Enum.TextXAlignment.Left;
		ZIndex = this.BaseZIndex;
		Parent = this.Container;
	}

	local nameBox = TextBoxModule(UDim2.new(0, 500, 0, 66))
	nameBox:SetDefaultText("Username")
	nameBox:SetKeyboardTitle("Add Friend")
	nameBox:SetKeyboardDescription("Enter a username")
	nameBox:SetSpacing(Vector2.new(16, 8))
	nameBox:SetPosition(UDim2.new(0, this.RightAlign, 0, 290))
	nameBox:SetZIndex(this.BaseZIndex)
	nameBox:SetParent(this.Container)
	nameBox.OnTextChanged:connect(function(text)
		typedName = text or ""
	end)

	local sendButton = Utility.Create'TextButton'
	{
		Name = "SendButton";
		Size = UDim2.new(0, 320, 0, 66);
		Position = UDim2.new(0, this.RightAlign, 1, -100 - 66);
		BorderSizePixel = 0;
		BackgroundColor3 = GlobalSettings.BlueButtonColor;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.ButtonSize;
		TextColor3 = GlobalSettings.TextSelectedColor;
		Text = "SEND REQUEST";
		ZIndex = this.BaseZIndex;
		Parent = this.Container;

		SoundManager:CreateSound('MoveSelection');
	}

	sendButton.MouseButton1Click:connect(function()
		local name = string.gsub(typedName, "^%s*(.-)%s*$", "%1")
		if name == "" then
			return
		end
		this:Close()
		spawn(function()
			local users = lookupUsers(name)
			if #users == 0 then
				showMessage("ADD FRIEND", "No player found called " .. name .. ".")
			else
				SideBar:RemoveAllItems()
				for i = 1, math.min(#users, 8) do
					local user = users[i]
					SideBar:AddItem(user.name, function()
						openUserOptions(user)
					end)
				end
				ScreenManager:OpenScreen(SideBar, false)
			end
		end)
	end)

	local baseFocus = this.Focus
	function this:Focus()
		baseFocus(this)
		GuiService.SelectedCoreObject = nameBox:GetContainer()
	end

	function this:GetPriority()
		return GlobalSettings.ElevatedPriority
	end

	return this
end

_G.OpenAddFriend = function()
	ScreenManager:OpenScreen(createAddFriendOverlay(), false)
end

local function createProfileOverlay(data)
	local this = BaseOverlay()
	local userId = userIdOf(data)

	local avatar = Utility.Create'ImageLabel'
	{
		Name = "AvatarImage";
		Size = UDim2.new(0, 420, 0, 420);
		BackgroundTransparency = 1;
		Image = Http.BaseUrl .. 'Thumbs/Avatar.ashx?width=420&height=420&userId=' .. tostring(userId);
		ZIndex = this.BaseZIndex;
	}
	this:SetImage(avatar)

	Utility.Create'TextLabel'
	{
		Name = "NameText";
		Size = UDim2.new(0, 0, 0, 0);
		Position = UDim2.new(0, this.RightAlign, 0, 136);
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.HeaderSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = tostring(data["display"] or data["Name"] or "");
		TextXAlignment = Enum.TextXAlignment.Left;
		ZIndex = this.BaseZIndex;
		Parent = this.Container;
	}

	local status = "Offline"
	if data["PlaceId"] and data["LastLocation"] then
		status = "Playing " .. tostring(data["LastLocation"])
	elseif isOnlineEntry(data) then
		status = "Online"
	end
	Utility.Create'TextLabel'
	{
		Name = "StatusText";
		Size = UDim2.new(0, 762, 0, 40);
		Position = UDim2.new(0, this.RightAlign, 0, 210);
		BackgroundTransparency = 1;
		Font = GlobalSettings.LightFont;
		FontSize = GlobalSettings.TitleSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = status;
		TextXAlignment = Enum.TextXAlignment.Left;
		ZIndex = this.BaseZIndex;
		Parent = this.Container;
	}

	local closeButton = Utility.Create'TextButton'
	{
		Name = "CloseButton";
		Size = UDim2.new(0, 320, 0, 66);
		Position = UDim2.new(0, this.RightAlign, 1, -100 - 66);
		BorderSizePixel = 0;
		BackgroundColor3 = GlobalSettings.BlueButtonColor;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.ButtonSize;
		TextColor3 = GlobalSettings.TextSelectedColor;
		Text = "CLOSE";
		ZIndex = this.BaseZIndex;
		Parent = this.Container;

		SoundManager:CreateSound('MoveSelection');
	}
	closeButton.MouseButton1Click:connect(function()
		this:Close()
	end)

	local baseFocus = this.Focus
	function this:Focus()
		baseFocus(this)
		GuiService.SelectedCoreObject = closeButton
	end

	return this
end

-- viewGridContainer - ScrollingGrid
-- friendData - FriendsData
-- sizeConstraint - limit view to this many items
-- updateFunc - function that will be called when FriendData update
-- options.onlineOnly - only list friends that are online or in a game
local createFriendsView = function(viewGridContainer, friendsData, sizeConstraint, updateFunc, options)
	local this = {}
	options = options or {}
	local filterText = ""
	local latestData = friendsData

	-- map of userId to presenceItem
	local presenceItems = {}
	local selectedItemOnFocus = nil
	local guiObjectToSortIndex = {}
	local presenceItemToData = {}

	local function openOptions(data)
		local userId = userIdOf(data)
		local name = tostring(data["display"] or data["Name"] or "this player")
		local base = "v1/users/" .. tostring(userId) .. "/"
		SideBar:RemoveAllItems()
		if isSentEntry(data) then
			SideBar:AddItem("UNSEND", function()
				spawn(function()
					if apiDelete("v1/friends/" .. tostring(userId)) then
						FriendsData.RemoveSentRequest(userId)
						FriendsData.Refresh()
						showMessage("FRIENDS", "Friend request to " .. name .. " cancelled.")
					else
						showMessage("FRIENDS", "Could not cancel the request to " .. name .. ".")
					end
				end)
			end)
		elseif isIncomingEntry(data) then
			SideBar:AddItem("ACCEPT", function()
				spawn(function()
					if not apiPost("v1/friends/" .. tostring(userId) .. "/accept") then
						apiPost(base .. "accept-friend-request")
					end
					FriendsData.Refresh()
				end)
			end)
			SideBar:AddItem("DECLINE", function()
				spawn(function()
					if not apiPost("v1/friends/" .. tostring(userId) .. "/decline") then
						apiPost(base .. "decline-friend-request")
					end
					FriendsData.Refresh()
				end)
			end)
		else
			if data["PlaceId"] and not data["IsPrivateSession"] then
				SideBar:AddItem(SIDE_BAR_ITEMS.JoinGame, function()
					GameJoinModule:StartGame(GameJoinModule.JoinType.Follow, userId)
				end)
			end
			SideBar:AddItem("VIEW PROFILE", function()
				ScreenManager:OpenScreen(createProfileOverlay(data), false)
			end)
		end
		addSocialItems(userId, name)
		if not isRequestEntry(data) then
			SideBar:AddItem("UNFRIEND", function()
				spawn(function()
					if not apiDelete("v1/friends/" .. tostring(userId)) then
						apiPost(base .. "unfriend")
					end
					FriendsData.Refresh()
				end)
			end)
		end
		ScreenManager:OpenScreen(SideBar, false)
	end

	local function connectSideBar(item)
		local container = item:GetContainer()
		container.MouseButton1Click:connect(function()
			local data = presenceItemToData[item]
			if not data then
				ScreenManager:OpenScreen(ErrorOverlayModule(Errors.Default), false)
			elseif isSearchEntry(data) then
				ScreenManager:OpenScreen(createAddFriendOverlay(), false)
			elseif not isHeaderEntry(data) then
				openOptions(data)
			end
		end)
	end

	-- add friend entry and friends, or only the pending requests
	local function visibleEntries(list)
		local addEntry = nil
		local friends = {}
		local requests = {}
		local incoming = {}
		local sent = {}
		local query = string.lower(filterText)
		for i = 1, #list do
			local data = list[i]
			if data then
				if isSearchEntry(data) then
					addEntry = data
				elseif isHeaderEntry(data) then
					-- requests have their own section, the header row is not used
				elseif isRequestEntry(data) then
					requests[#requests + 1] = data
					if isSentEntry(data) then
						sent[#sent + 1] = data
					else
						incoming[#incoming + 1] = data
					end
				else
					local keep = true
					if options.onlineOnly then
						keep = isOnlineEntry(data)
					elseif query ~= "" then
						local name = string.lower(tostring(data["display"] or data["Name"] or ""))
						keep = string.find(name, query, 1, true) ~= nil
					end
					if keep then
						friends[#friends + 1] = data
					end
				end
			end
		end

		if options.requestsOnly then
			return requests
		end
		if options.incomingOnly then
			return incoming
		end
		if options.sentOnly then
			return sent
		end
		if options.onlineOnly then
			return friends
		end
		local out = {}
		if addEntry then
			out[#out + 1] = addEntry
		end
		for i = 1, #friends do
			out[#out + 1] = friends[i]
		end
		return out
	end

	local function onFriendsUpdated(allData, silent)
		latestData = allData
		local newFriendsData = visibleEntries(allData)
		local size = #newFriendsData
		if sizeConstraint then
			size = math.min(size, sizeConstraint)
		end

		-- map of valid userIds to bool
		local validEntries = {}

		-- a,b are guiObjects
		local function sortGridItems(a, b)
			if guiObjectToSortIndex[a] and guiObjectToSortIndex[b] then
				return guiObjectToSortIndex[a] < guiObjectToSortIndex[b]
			end
			if guiObjectToSortIndex[a] then return true end
			if guiObjectToSortIndex[b] then return false end
			return a.Name < b.Name
		end

		-- refresh view
		for i = 1, size do
			local data = newFriendsData[i]
			if data then
				local idStr = tostring(data.UserId or data["robloxuid"])
				local presenceItem = presenceItems[idStr]
				if not presenceItem then
					presenceItem = FriendPresenceItem(UDim2.new(0, 446, 0, 114), idStr)
					presenceItems[idStr] = presenceItem
					viewGridContainer:AddItem(presenceItem:GetContainer())
					connectSideBar(presenceItem)
				end
				presenceItemToData[presenceItem] = data
				setPresenceData(presenceItem, data)
				validEntries[idStr] = true
				guiObjectToSortIndex[presenceItem:GetContainer()] = i
				if i == 1 then
					selectedItemOnFocus = presenceItem:GetContainer()
				end
			end
		end

		-- remove items if needed
		for userId,presenceItem in pairs(presenceItems) do
			if not validEntries[userId] then
				local container = presenceItem:GetContainer()
				guiObjectToSortIndex[container] = nil
				viewGridContainer:RemoveItem(container)
				presenceItems[userId] = nil
				presenceItem:Destroy()
				presenceItem = nil
			end
		end

		viewGridContainer:SortItems(sortGridItems)

		if updateFunc and not silent then
			updateFunc(#newFriendsData)
		end
	end

	onFriendsUpdated(friendsData, true)
	FriendsData.ConnectUpdateEvent(function(newData)
		onFriendsUpdated(newData)
	end)

	function this:SetFilter(text)
		filterText = text or ""
		onFriendsUpdated(latestData)
	end

	function this:GetVisibleCount()
		return #visibleEntries(latestData)
	end

	function this:GetDefaultFocusItem()
		return selectedItemOnFocus
	end

	return this
end

return createFriendsView
