--[[
			// SocialPane.lua
]]
local CoreGui = Game:GetService("CoreGui")
local GuiRoot = CoreGui:FindFirstChild("RobloxGui")
local Modules = GuiRoot:FindFirstChild("Modules")
local GuiService = game:GetService('GuiService')
local ContextActionService = game:GetService('ContextActionService')

local AssetManager = require(Modules:FindFirstChild('AssetManager'))
local EventHub = require(Modules:FindFirstChild('EventHub'))
local Utility = require(Modules:FindFirstChild('Utility'))
local FriendsData = require(Modules:FindFirstChild('FriendsData'))
local FriendsView = require(Modules:FindFirstChild('FriendsView'))
local GlobalSettings = require(Modules:FindFirstChild('GlobalSettings'))
local ScrollingGridModule = require(Modules:FindFirstChild('ScrollingGrid'))
local SocialScreenModule = require(Modules:FindFirstChild('SocialScreen'))
local ScreenManager = require(Modules:FindFirstChild('ScreenManager'))
local Strings = require(Modules:FindFirstChild('LocalizedStrings'))
local LoadingWidget = require(Modules:FindFirstChild('LoadingWidget'))
local SoundManager = require(Modules:FindFirstChild('SoundManager'))
local TextBoxModule = require(Modules:FindFirstChild('TextBox'))
local FriendPresenceItem = require(Modules:FindFirstChild('FriendPresenceItem'))
local SideBarModule = require(Modules:FindFirstChild('SideBar'))

--[[ Constants ]]--
local GRID_SIZE = UDim2.new(1, 0, 1, 0)
local GRID_ROWS = 5
local GRID_COLUMNS = 4
local GRID_DIRECTION = 'Horizontal'

local function CreateBlockPane(parent)
	local this = {}
	local isPaneFocused = false
	local selectedObject = nil
	local items = {}
	local blockSideBar = SideBarModule()

	local container = Utility.Create'Frame'
	{
		Name = 'BlockPane';
		Size = UDim2.new(1, 0, 1, 0);
		BackgroundTransparency = 1;
		Visible = false;
		Parent = parent;
	}
	local titleLabel = Utility.Create'TextLabel'
	{
		Name = "BlocklistTitle";
		Size = UDim2.new(0, 0, 0, 33);
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.SubHeaderSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		TextXAlignment = Enum.TextXAlignment.Left;
		Text = "BLOCKLIST";
		Parent = container;
	}
	local gridContainer = Utility.Create'Frame'
	{
		Name = "BlocklistContainer";
		Size = UDim2.new(0, 1438, 0, 610);
		Position = UDim2.new(0, 0, 0, 33);
		BackgroundTransparency = 1;
		Parent = container;
	}
	local emptyText = Utility.Create'TextLabel'
	{
		Name = "EmptyText";
		Size = UDim2.new(0, 500, 0, 72);
		Position = UDim2.new(0.5, -250, 0, 200);
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.ButtonSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = "You have not blocked anyone.";
		Visible = false;
		Parent = container;
	}
	local grid = ScrollingGridModule()
	grid:SetSize(UDim2.new(1, 0, 1, 0))
	grid:SetCellSize(Vector2.new(446, 114))
	grid:SetSpacing(Vector2.new(50, 10))
	grid:SetScrollDirection(grid.Enum.ScrollDirection.Horizontal)
	grid:SetPosition(UDim2.new(0, 0, 0, 0))
	grid:SetParent(gridContainer)

	local function populate()
		for id, item in pairs(items) do
			grid:RemoveItem(item:GetContainer())
			item:Destroy()
			items[id] = nil
		end
		local list = FriendsData.GetBlockedList()
		local order = {}
		selectedObject = nil
		for i = 1, #list do
			local user = list[i]
			local idStr = tostring(user.id)
			local item = FriendPresenceItem(UDim2.new(0, 446, 0, 114), idStr)
			items[idStr] = item
			grid:AddItem(item:GetContainer())
			item:SetAvatarImage(user.id)
			item:SetNameText(user.name)
			item:SetPresence("Blocked", false)
			order[item:GetContainer()] = i
			if not selectedObject then
				selectedObject = item:GetContainer()
			end
			item:GetContainer().MouseButton1Click:connect(function()
				blockSideBar:RemoveAllItems()
				blockSideBar:AddItem("UNBLOCK", function()
					spawn(function()
						if _G.B16Unblock then
							_G.B16Unblock(user.id, user.name)
						end
						populate()
					end)
				end)
				ScreenManager:OpenScreen(blockSideBar, false)
			end)
		end
		grid:SortItems(function(a, b)
			return (order[a] or 0) < (order[b] or 0)
		end)
		emptyText.Visible = #list == 0
	end

	function this:GetName()
		return "BLOCKLIST"
	end

	function this:IsFocused()
		return isPaneFocused
	end

	function this:Show()
		populate()
		container.Visible = true
		self.TransitionTweens = ScreenManager:DefaultFadeIn(container)
		ScreenManager:PlayDefaultOpenSound()
	end

	function this:Hide()
		container.Visible = false
		ScreenManager:DefaultCancelFade(self.TransitionTweens)
		self.TransitionTweens = nil
	end

	function this:Focus()
		isPaneFocused = true
		if selectedObject then
			GuiService.SelectedCoreObject = selectedObject
		end
	end

	function this:RemoveFocus()
		isPaneFocused = false
		local current = GuiService.SelectedCoreObject
		if current and current:IsDescendantOf(container) then
			GuiService.SelectedCoreObject = nil
		end
	end

	function this:SetPosition(newPosition)
		container.Position = newPosition
	end

	function this:SetParent(newParent)
		container.Parent = newParent
	end

	function this:IsAncestorOf(object)
		return container and container:IsAncestorOf(object)
	end

	return this
end

_G.CreateBlockPane = CreateBlockPane

local function CreateSocialPane(parent)
	local this = {}

	local BREAK_COLOR = Color3.new(78/255, 78/255, 78/255)
	local DISPLAY_FRIEND_COUNT = 15
	local SIDE_BAR_ITEMS = {
		string.upper(Strings:LocalizedString("JoinGameWord"));
		string.upper(Strings:LocalizedString("ViewGameDetailsWord"));
		string.upper(Strings:LocalizedString("InviteToPartyWord"));
		string.upper(Strings:LocalizedString("ViewGamerCardWord"));
	}

	local moreFriendsScreen = nil
	local myFriendsView = nil
	local isPaneFocused = false
	local defaultSelectionObject = nil

	local noSelectionObject = Utility.Create'ImageLabel'
	{
		BackgroundTransparency = 1;
	}

	local SocialPaneContainer = Utility.Create'Frame'
	{
		Name = 'SocialPane';
		Size = UDim2.new(1, 0, 1, 0);
		BackgroundTransparency = 1;
		Visible = false;
		SelectionImageObject = noSelectionObject;
		Parent = parent;
	}
	--[[ Collapsible sections ]]--
	local HEADER_HEIGHT = 44
	local sections = {}

	local function relayout()
		local y = 0
		for i = 1, #sections do
			local section = sections[i]
			section.Header.Visible = section.Shown
			if section.Shown then
				section.Header.Position = UDim2.new(0, 0, 0, y)
				y = y + HEADER_HEIGHT
				section.Content.Visible = section.Expanded
				if section.Expanded then
					section.Content.Position = UDim2.new(0, 0, 0, y)
					y = y + section.Height + section.Gap
				else
					y = y + 8
				end
			else
				section.Content.Visible = false
			end
		end
	end

	local function createSection(titleText, contentHeight, gap)
		local section = { Title = titleText; Expanded = true; Shown = false; Height = contentHeight; Gap = gap; Content = nil; }
		local header = Utility.Create'ImageButton'
		{
			Name = titleText .. "Header";
			Size = UDim2.new(0, 760, 0, HEADER_HEIGHT);
			BackgroundTransparency = 1;
			BackgroundColor3 = Color3.new(1, 1, 1);
			BorderSizePixel = 0;
			Visible = false;
			SelectionImageObject = noSelectionObject;
			Parent = SocialPaneContainer;
		}
		local arrow = Utility.Create'ImageLabel'
		{
			Name = "Arrow";
			Position = UDim2.new(0, 14, 0.5, -13);
			BackgroundTransparency = 1;
			Parent = header;
		}
		local label = Utility.Create'TextLabel'
		{
			Name = "Title";
			Size = UDim2.new(0, 0, 1, 0);
			Position = UDim2.new(0, 60, 0, 0);
			BackgroundTransparency = 1;
			Font = GlobalSettings.RegularFont;
			FontSize = GlobalSettings.SubHeaderSize;
			TextColor3 = GlobalSettings.WhiteTextColor;
			TextXAlignment = Enum.TextXAlignment.Left;
			Text = titleText;
			Parent = header;
		}
		local function updateArrow()
			local uri = section.Expanded and 'rbxasset://textures/ui/Shell/Icons/SectionTriangleUp'
				or 'rbxasset://textures/ui/Shell/Icons/SectionTriangleDown'
			AssetManager.LocalImage(arrow, uri, {['720'] = UDim2.new(0,20,0,12); ['1080'] = UDim2.new(0,28,0,16)})
			arrow.Position = UDim2.new(0, 14, 0.5, -arrow.Size.Y.Offset / 2)
		end
		updateArrow()
		header.SelectionGained:connect(function()
			header.BackgroundTransparency = 0.85
		end)
		header.SelectionLost:connect(function()
			header.BackgroundTransparency = 1
		end)
		header.MouseButton1Click:connect(function()
			section.Expanded = not section.Expanded
			updateArrow()
			if not section.Expanded and section.Content then
				local selected = GuiService.SelectedCoreObject
				if selected and selected:IsDescendantOf(section.Content) then
					GuiService.SelectedCoreObject = header
				end
			end
			relayout()
		end)
		function section:SetCount(count, showCount)
			section.Shown = count > 0
			label.Text = showCount and (titleText .. "  (" .. tostring(count) .. ")") or titleText
			relayout()
		end
		section.Header = header
		sections[#sections + 1] = section
		return section
	end

	GuiService.Changed:connect(function(prop)
		if prop ~= 'SelectedCoreObject' then
			return
		end
		local selected = GuiService.SelectedCoreObject
		if not selected then
			return
		end
		for i = 1, #sections do
			local section = sections[i]
			if section.Content and section.Shown and selected:IsDescendantOf(section.Content)
				and selected.NextSelectionUp == nil then
				selected.NextSelectionUp = section.Header
			end
		end
	end)

	local friendsSection = createSection("FRIENDS", 244, 56)
	local requestsSection = createSection("FRIEND REQUESTS", 130, 12)
	local sentSection = createSection("SENT REQUESTS", 130, 12)
	local blockedSection = createSection("BLOCKED", 130, 12)

	--[[ Online Friends ]]--
	local onlineFriendsTitle = Utility.Create'TextLabel'
	{
		Name = "OnlineFriendsTitle";
		Size = UDim2.new(0, 0, 0, 33);
		Position = UDim2.new();
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.SubHeaderSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		TextXAlignment = Enum.TextXAlignment.Left;
		Text = string.upper(Strings:LocalizedString("OnlineFriendsWords"));
		Visible = false;
		Parent = SocialPaneContainer;
	}
	local searchBox = TextBoxModule(UDim2.new(0, 420, 0, 40))
	searchBox:SetDefaultText("Search Friends")
	searchBox:SetKeyboardTitle("Search Friends")
	searchBox:SetKeyboardDescription("Type a friend's name")
	searchBox:SetSpacing(Vector2.new(12, 4))
	searchBox:SetPosition(UDim2.new(0, 1438 - 420, 0, -4))
	searchBox:SetParent(SocialPaneContainer)
	do
		local searchContainer = searchBox:GetContainer()
		searchContainer.Selectable = false
		searchContainer.Active = false
	end
	searchBox.OnTextChanged:connect(function(text)
		if myFriendsView then
			myFriendsView:SetFilter(text)
		end
	end)
	local onlineFriendsContainer = Utility.Create'Frame'
	{
		Name = "OnlineFriendsContainer";
		Size = UDim2.new(0, 1438, 0, 244);
		Position = UDim2.new(0, 0, 0, HEADER_HEIGHT);
		BackgroundTransparency = 1;
		Parent = SocialPaneContainer;
	}
	local moreFriendsButton = Utility.Create'ImageButton'
	{
		Name = "MoreButton";
		BackgroundTransparency = 1;

		SoundManager:CreateSound('MoveSelection');
	}
	AssetManager.LocalImage(moreFriendsButton,
		'rbxasset://textures/ui/Shell/Buttons/MoreButton', {['720'] = UDim2.new(0,67,0,28); ['1080'] = UDim2.new(0,100,0,42);})
	moreFriendsButton.Position = UDim2.new(1, -moreFriendsButton.Size.X.Offset, 1, 12)

	local function updateMoreImage(isSelected)
		local uri = isSelected and 'rbxasset://textures/ui/Shell/Buttons/MoreButtonSelected'
			or 'rbxasset://textures/ui/Shell/Buttons/MoreButton'
		AssetManager.LocalImage(moreFriendsButton, uri, {['720'] = UDim2.new(0,72,0,33); ['1080'] = UDim2.new(0,108,0,50);})
	end
	moreFriendsButton.SelectionGained:connect(function()
		updateMoreImage(true)
	end)
	moreFriendsButton.SelectionLost:connect(function()
		updateMoreImage(false)
	end)

	local friendsScrollingGrid = ScrollingGridModule()
	friendsScrollingGrid:SetSize(UDim2.new(1, 0, 1, 0))
	friendsScrollingGrid:SetCellSize(Vector2.new(446, 114))
	friendsScrollingGrid:SetSpacing(Vector2.new(50, 10))
	friendsScrollingGrid:SetScrollDirection(friendsScrollingGrid.Enum.ScrollDirection.Horizontal)
	friendsScrollingGrid:SetPosition(UDim2.new(0, 0, 0, 0))
	local friendsScrollingGridContainer = friendsScrollingGrid:GetGuiObject()
	friendsScrollingGridContainer.Visible = false
	friendsScrollingGrid:SetParent(onlineFriendsContainer)
	friendsSection.Content = onlineFriendsContainer

	--[[ Friend Requests ]]--
	local requestsContainer = Utility.Create'Frame'
	{
		Name = "RequestsContainer";
		Size = UDim2.new(0, 1438, 0, 130);
		BackgroundTransparency = 1;
		Visible = false;
		Parent = SocialPaneContainer;
	}
	requestsSection.Content = requestsContainer
	local requestsScrollingGrid = ScrollingGridModule()
	requestsScrollingGrid:SetSize(UDim2.new(1, 0, 1, 0))
	requestsScrollingGrid:SetCellSize(Vector2.new(446, 114))
	requestsScrollingGrid:SetSpacing(Vector2.new(50, 10))
	requestsScrollingGrid:SetScrollDirection(requestsScrollingGrid.Enum.ScrollDirection.Horizontal)
	requestsScrollingGrid:SetPosition(UDim2.new(0, 0, 0, 0))
	requestsScrollingGrid:SetParent(requestsContainer)

	local sentContainer = Utility.Create'Frame'
	{
		Name = "SentContainer";
		Size = UDim2.new(0, 1438, 0, 130);
		BackgroundTransparency = 1;
		Visible = false;
		Parent = SocialPaneContainer;
	}
	sentSection.Content = sentContainer
	local sentScrollingGrid = ScrollingGridModule()
	sentScrollingGrid:SetSize(UDim2.new(1, 0, 1, 0))
	sentScrollingGrid:SetCellSize(Vector2.new(446, 114))
	sentScrollingGrid:SetSpacing(Vector2.new(50, 10))
	sentScrollingGrid:SetScrollDirection(sentScrollingGrid.Enum.ScrollDirection.Horizontal)
	sentScrollingGrid:SetPosition(UDim2.new(0, 0, 0, 0))
	sentScrollingGrid:SetParent(sentContainer)

	--[[ Blocked ]]--
	local blockedContainer = Utility.Create'Frame'
	{
		Name = "BlockedContainer";
		Size = UDim2.new(0, 1438, 0, 130);
		BackgroundTransparency = 1;
		Visible = false;
		Parent = SocialPaneContainer;
	}
	blockedSection.Content = blockedContainer
	local blockedGrid = ScrollingGridModule()
	blockedGrid:SetSize(UDim2.new(1, 0, 1, 0))
	blockedGrid:SetCellSize(Vector2.new(446, 114))
	blockedGrid:SetSpacing(Vector2.new(50, 10))
	blockedGrid:SetScrollDirection(blockedGrid.Enum.ScrollDirection.Horizontal)
	blockedGrid:SetPosition(UDim2.new(0, 0, 0, 0))
	blockedGrid:SetParent(blockedContainer)
	local blockedItems = {}
	local blockSideBar = SideBarModule()

	local function populateBlocked()
		for id, item in pairs(blockedItems) do
			blockedGrid:RemoveItem(item:GetContainer())
			item:Destroy()
			blockedItems[id] = nil
		end
		local list = FriendsData.GetBlockedList()
		local order = {}
		for i = 1, #list do
			local user = list[i]
			local idStr = tostring(user.id)
			local item = FriendPresenceItem(UDim2.new(0, 446, 0, 114), idStr)
			blockedItems[idStr] = item
			blockedGrid:AddItem(item:GetContainer())
			item:SetAvatarImage(user.id)
			item:SetNameText(user.name)
			item:SetPresence("Blocked", false)
			order[item:GetContainer()] = i
			item:GetContainer().MouseButton1Click:connect(function()
				blockSideBar:RemoveAllItems()
				blockSideBar:AddItem("UNBLOCK", function()
					spawn(function()
						if _G.B16Unblock then
							_G.B16Unblock(user.id, user.name)
						end
						populateBlocked()
					end)
				end)
				ScreenManager:OpenScreen(blockSideBar, false)
			end)
		end
		blockedGrid:SortItems(function(a, b)
			return (order[a] or 0) < (order[b] or 0)
		end)
		blockedSection:SetCount(#list, true)
	end

	local function setRequestsVisible(count)
		requestsSection:SetCount(count, true)
	end
	local function setSentVisible(count)
		sentSection:SetCount(count, true)
	end

	--[[ No Friends Online ]]--
	local noFriendsIcon = Utility.Create'ImageLabel'
	{
		Name = "noFriendsIcon";
		Size = UDim2.new(0, 296, 0, 259);
		Position = UDim2.new(0.5, -296/2, 0, 100);
		BackgroundTransparency = 1;
		Image = 'rbxasset://textures/ui/Shell/Icons/FriendsIcon@1080.png';
		Visible = false;
		Parent = SocialPaneContainer;
	}
	local noFriendsText = Utility.Create'TextLabel'
	{
		Name = "NoFriendsText";
		Size = UDim2.new(0, 500, 0, 72);
		BackgroundTransparency = 1;
		Font = GlobalSettings.RegularFont;
		FontSize = GlobalSettings.ButtonSize;
		TextColor3 = GlobalSettings.WhiteTextColor;
		Text = Strings:LocalizedString("NoFriendsPhrase");
		TextYAlignment = Enum.TextYAlignment.Top;
		TextWrapped = true;
		Visible = false;
		Parent = SocialPaneContainer;
	}
	noFriendsText.Position = UDim2.new(0.5, -noFriendsText.Size.X.Offset/2, 0,
		noFriendsIcon.Position.Y.Offset + noFriendsIcon.Size.Y.Offset + 32)

	--[[ Content Functions ]]--
	local function setPaneContentVisible(hasOnlineFriends)
		noFriendsIcon.Visible = not hasOnlineFriends
		noFriendsText.Visible = not hasOnlineFriends
		--
		friendsSection:SetCount(hasOnlineFriends and 1 or 0, false)
		--
		defaultSelectionObject = hasOnlineFriends and myFriendsView:GetDefaultFocusItem() or nil
	end

	local function onFriendsUpdated(friendCount)
		local hasOnlineFriends = friendCount > 0
		setPaneContentVisible(hasOnlineFriends)
		if hasOnlineFriends then
			if friendCount > DISPLAY_FRIEND_COUNT and not moreFriendsButton.Parent then
				moreFriendsButton.Parent = onlineFriendsContainer
			elseif friendCount < DISPLAY_FRIEND_COUNT and moreFriendsButton.Parent then
				moreFriendsButton.Parent = nil
			end
		end
	end

	local function loadFriendsView()
		local friendsData = FriendsData.GetOnlineFriendsAsync()
		local displayCount = math.min(#friendsData, DISPLAY_FRIEND_COUNT)
		myFriendsView = FriendsView(friendsScrollingGrid, friendsData, DISPLAY_FRIEND_COUNT, onFriendsUpdated)
		onFriendsUpdated(myFriendsView:GetVisibleCount())

		if isPaneFocused then
			GuiService.SelectedCoreObject = defaultSelectionObject
		end

		local myRequestsView = FriendsView(requestsScrollingGrid, friendsData, nil, setRequestsVisible, { incomingOnly = true })
		setRequestsVisible(myRequestsView:GetVisibleCount())
		local mySentView = FriendsView(sentScrollingGrid, friendsData, nil, setSentVisible, { sentOnly = true })
		setSentVisible(mySentView:GetVisibleCount())

		moreFriendsScreen = SocialScreenModule(Strings:LocalizedString("OnlineFriendsWords"), Strings:LocalizedString("FriendsWord"))
		moreFriendsButton.MouseButton1Click:connect(function()
			EventHub:dispatchEvent(EventHub.Notifications["OpenSocialScreen"], moreFriendsScreen);
		end)
	end

	local loader = LoadingWidget(
		{ Parent = SocialPaneContainer }, { loadFriendsView }
	)

	spawn(function()
		loader:AwaitFinished()
		loader:Cleanup()
		friendsScrollingGridContainer.Visible = true
	end)

	function this:GetName()
		return 'PEOPLE'
	end

	function this:IsFocused()
		return isPaneFocused
	end

	--[[ Public API ]]--
	function this:Show()
		spawn(populateBlocked)
		SocialPaneContainer.Visible = true
		self.TransitionTweens = ScreenManager:DefaultFadeIn(SocialPaneContainer)
		ScreenManager:PlayDefaultOpenSound()
	end

	function this:Hide()
		SocialPaneContainer.Visible = false
		ScreenManager:DefaultCancelFade(self.TransitionTweens)
		self.TransitionTweens = nil
	end

	function this:Focus()
		-- TODO: Hook in the hidden selection after figuring how how to know how
		-- panes take focus (ie, bumper, tab, etc)
		isPaneFocused = true
		ContextActionService:BindCoreAction("FocusFriendSearch",
			function(actionName, inputState, inputObject)
				if inputState == Enum.UserInputState.End then
					searchBox:CaptureFocus()
				end
			end,
			false, Enum.KeyCode.ButtonY)
		if defaultSelectionObject then
			GuiService.SelectedCoreObject = defaultSelectionObject
		end
	end

	function this:RemoveFocus()
		isPaneFocused = false
		ContextActionService:UnbindCoreAction("FocusFriendSearch")
		local selectedObject = GuiService.SelectedCoreObject
		if selectedObject and selectedObject:IsDescendantOf(SocialPaneContainer) then
			GuiService.SelectedCoreObject = nil
		end
	end

	function this:SetPosition(newPosition)
		SocialPaneContainer.Position = newPosition
	end

	function this:SetParent(newParent)
		SocialPaneContainer.Parent = newParent
	end

	function this:IsAncestorOf(object)
		return SocialPaneContainer and SocialPaneContainer:IsAncestorOf(object)
	end

	return this
end

return CreateSocialPane
